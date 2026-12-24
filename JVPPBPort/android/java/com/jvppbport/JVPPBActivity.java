// JVPPBPort for Android: SDL's activity plus what the game needs from the
// Java side (called from JVPPBPort/src/android.c).
package com.jvppbport;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Presentation;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.res.Configuration;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.media.AudioAttributes;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.text.InputType;
import android.text.method.PasswordTransformationMethod;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.ContextThemeWrapper;
import android.view.Display;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.CompoundButton;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.os.CombinedVibration;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.VibratorManager;
import android.view.InputDevice;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Collections;
import javax.net.ssl.HttpsURLConnection;
import org.libsdl.app.SDLActivity;

public class JVPPBActivity extends SDLActivity {
    private static final int PICK_ROM = 1;
    private static final long MAX_ROM_SIZE = 64L << 20;  // anything bigger is surely not the ROM

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        findBuiltOrientation();  // (before SDL asks for an orientation)
        super.onCreate(savedInstanceState);
        watchDisplays();
        // The flipper buttons are at the bottom corners: keep Android's
        // edge-swipe "back" gesture away from there (it would pause the
        // game when a thumb slides off a button). Android allows this for
        // the lowest 200 dp of each side.
        if (Build.VERSION.SDK_INT >= 29) {
            final View root = getWindow().getDecorView();
            root.addOnLayoutChangeListener(new View.OnLayoutChangeListener() {
                @Override
                public void onLayoutChange(View v, int left, int top, int right, int bottom,
                                           int oldLeft, int oldTop, int oldRight, int oldBottom) {
                    int height = bottom - top, limit = (int) (200 * getResources().getDisplayMetrics().density);
                    v.setSystemGestureExclusionRects(
                        Collections.singletonList(new Rect(0, Math.max(0, height - limit), right - left, height)));
                }
            });
        }
    }

    // ---- RetroAchievements ----
    // One request (src/http.c, on its own thread). Returns two bytes of HTTP
    // status and the reply, or null. Java checks the server's certificate.
    public static byte[] http(String url, byte[] post, String type, String agent, int timeout) {
        HttpsURLConnection connection = null;
        try {
            connection = (HttpsURLConnection) new URL(url).openConnection();  // (anything but https fails here)
            connection.setConnectTimeout(timeout);
            connection.setReadTimeout(timeout);
            connection.setInstanceFollowRedirects(false);
            connection.setUseCaches(false);
            connection.setRequestProperty("User-Agent", agent);
            if (post.length > 0) {
                connection.setRequestMethod("POST");
                connection.setDoOutput(true);
                connection.setFixedLengthStreamingMode(post.length);
                connection.setRequestProperty("Content-Type", type);
                try (OutputStream out = connection.getOutputStream()) {
                    out.write(post);
                }
            }
            int status = connection.getResponseCode();
            ByteArrayOutputStream reply = new ByteArrayOutputStream();
            reply.write(status >> 8);
            reply.write(status);
            try (InputStream in = status >= 400 ? connection.getErrorStream() : connection.getInputStream()) {
                byte[] buffer = new byte[1 << 14];
                int n;
                while (in != null && (n = in.read(buffer)) > 0 && reply.size() < (8 << 20))
                    reply.write(buffer, 0, n);
            }
            return reply.toByteArray();
        } catch (IOException | RuntimeException e) {
            // (Only the kind of error: the request holds the player's token.)
            Log.w(TAG, "RetroAchievements: " + e.getClass().getSimpleName());
            return null;
        } finally {
            Arrays.fill(post, (byte) 0);
            if (connection != null)
                connection.disconnect();
        }
    }

    // How far the camera's cutout reaches down into the screen, in pixels
    // (retro.c keeps its pop-ups clear of it). Called on the game's thread.
    public static int cutoutTop() {
        if (Build.VERSION.SDK_INT < 28)
            return 0;
        WindowInsets insets = ((JVPPBActivity) SDLActivity.getContext()).getWindow().getDecorView().getRootWindowInsets();
        return insets == null || insets.getDisplayCutout() == null ? 0 : insets.getDisplayCutout().getSafeInsetTop();
    }

    // ---- The log-in window ----
    // Opened by src/retrologin.c. Ordinary Android text fields, so the
    // player's own keyboard works, and password managers can fill them in.
    private static native void nativeLogIn(byte[] user, byte[] password);  // (null: closed)

    // Called on the game's thread.
    public static void logIn(byte[] user, byte[] message) {
        final JVPPBActivity activity = (JVPPBActivity) SDLActivity.getContext();
        final String name = new String(user, StandardCharsets.UTF_8), text = new String(message, StandardCharsets.UTF_8);
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                activity.showLogIn(name, text);
            }
        });
    }

    private EditText logInField(LinearLayout box, String hint, String autofill, int type, int action) {
        EditText field = new EditText(box.getContext());
        field.setHint(hint);
        field.setInputType(InputType.TYPE_CLASS_TEXT | type);
        field.setSingleLine(true);
        if ((type & InputType.TYPE_TEXT_VARIATION_PASSWORD) != 0)
            field.setTransformationMethod(PasswordTransformationMethod.getInstance());
        field.setImeOptions(action | EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        field.setAutofillHints(autofill);
        field.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_YES);
        box.addView(field);
        return field;
    }

    private void showLogIn(String name, String message) {
        if (isFinishing()) {
            nativeLogIn(null, null);
            return;
        }
        ContextThemeWrapper context = new ContextThemeWrapper(this, android.R.style.Theme_DeviceDefault_Light_Dialog_Alert);
        int edge = (int) (20 * getResources().getDisplayMetrics().density);
        LinearLayout box = new LinearLayout(context);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(edge, edge / 4, edge, 0);
        TextView text = new TextView(context);
        text.setText(message);
        box.addView(text);
        final EditText user = logInField(box, "User name", View.AUTOFILL_HINT_USERNAME,
                                         InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS, EditorInfo.IME_ACTION_NEXT);
        final EditText password = logInField(box, "Password", View.AUTOFILL_HINT_PASSWORD,
                                             InputType.TYPE_TEXT_VARIATION_PASSWORD, EditorInfo.IME_ACTION_GO);
        CheckBox show = new CheckBox(context);
        show.setText("Show password");
        show.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            @Override
            public void onCheckedChanged(CompoundButton button, boolean on) {
                password.setTransformationMethod(on ? null : PasswordTransformationMethod.getInstance());
                password.setSelection(password.length());
            }
        });
        box.addView(show);
        user.setText(name);
        ScrollView scroll = new ScrollView(context);
        scroll.addView(box);
        final AlertDialog dialog = new AlertDialog.Builder(context)
            .setTitle("Log in to RetroAchievements")
            .setView(scroll)
            .setNegativeButton("Cancel", null)
            .setPositiveButton("Log in", null)
            .create();
        final boolean[] sent = {false};
        dialog.setCanceledOnTouchOutside(false);
        dialog.setOnDismissListener(new DialogInterface.OnDismissListener() {
            @Override
            public void onDismiss(DialogInterface d) {
                password.setText("");
                if (!sent[0])
                    nativeLogIn(null, null);
            }
        });
        dialog.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE
                                              | WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE);
        dialog.show();
        final Button go = dialog.getButton(DialogInterface.BUTTON_POSITIVE);
        go.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                // (Spaces around a pasted name are never meant; a password is left as it is.)
                String name = user.getText().toString().trim();
                if (name.isEmpty() || password.length() == 0) {
                    (name.isEmpty() ? user : password).requestFocus();
                    return;
                }
                byte[] secret = password.getText().toString().getBytes(StandardCharsets.UTF_8);
                sent[0] = true;
                nativeLogIn(name.getBytes(StandardCharsets.UTF_8), secret);
                Arrays.fill(secret, (byte) 0);
                dialog.dismiss();
            }
        });
        password.setOnEditorActionListener(new TextView.OnEditorActionListener() {
            @Override
            public boolean onEditorAction(TextView v, int action, KeyEvent event) {
                if (action != EditorInfo.IME_ACTION_GO)
                    return false;
                go.performClick();
                return true;
            }
        });
        (name.isEmpty() ? user : password).requestFocus();
    }

    // ---- Rotation ----
    // Options -> SCREEN -> ROTATION (JVPPBPort/src/view.c's PORT_ROTATION_*).
    // Always a fixed way up, never by the motion sensor. With nothing chosen
    // it's portrait, or landscape on small devices built that way: those whose
    // screen is (or is square), and those that are sideways with a game
    // controller when the game starts (handhelds, whose panel may be a phone's
    // turned round).
    private static volatile int sRotation;  // 0 nothing chosen, 1 PORTRAIT, 2 LANDSCAPE
    private static int sLandscape = ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE;  // this device's right way up
    private static boolean sBuiltLandscape;
    private static boolean sKeepTurn;  // sideways already: stay that way up, whichever of the two it is

    private void findBuiltOrientation() {
        Configuration config = getResources().getConfiguration();
        Display.Mode mode = getWindowManager().getDefaultDisplay().getMode();
        if (config.smallestScreenWidthDp >= 600)
            return;
        if (mode.getPhysicalWidth() >= mode.getPhysicalHeight()) {
            sBuiltLandscape = true;
            sLandscape = ActivityInfo.SCREEN_ORIENTATION_NOSENSOR;
        } else if (config.orientation == Configuration.ORIENTATION_LANDSCAPE && hasGamepad()) {
            sBuiltLandscape = true;
            sKeepTurn = true;
        }
    }

    private static boolean hasGamepad() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice device = InputDevice.getDevice(id);
            if (device != null && !device.isVirtual()
                && (device.getSources() & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD)
                return true;
        }
        return false;
    }

    private void applyRotation() {
        boolean landscape = sRotation == 2 || (sRotation == 0 && sBuiltLandscape);
        boolean now = getResources().getConfiguration().orientation == Configuration.ORIENTATION_LANDSCAPE;
        setRequestedOrientation(!landscape ? ActivityInfo.SCREEN_ORIENTATION_PORTRAIT
                                : sKeepTurn && now ? ActivityInfo.SCREEN_ORIENTATION_LOCKED : sLandscape);
    }

    // SDL asks for an orientation when its window is made: always ours.
    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        applyRotation();
    }

    // Called on the game's thread.
    public static void rotate(int mode) {
        final JVPPBActivity activity = (JVPPBActivity) SDLActivity.getContext();
        sRotation = mode;
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                activity.applyRotation();
            }
        });
    }

    // ---- The second screen ----
    // Handhelds with two screens: Android calls the other one a second
    // display, and a Presentation is a window on it. The game (android.c) is
    // told its size when there is one, and asks for the window when Options'
    // DUAL SCREEN is on; the pictures then go straight to its surface.
    private static final String TAG = "JVPPBPort";
    private DisplayManager mDisplays;
    private DisplayManager.DisplayListener mDisplayListener;
    private Display mSecondDisplay;
    private SecondScreen mSecond;
    private boolean mSecondWanted, mStarted;

    // (w, h: 0 when the second screen is gone. The dpi are real ones, 0 if unknown.)
    private static native void nativeSecondArea(int w, int h, float mainDpi, float secondDpi,
                                                int mainW, int mainH, String model);
    private static native void nativeSecondSurface(Surface surface);
    private static native void nativeSecondTouch(int what, int id, float x, float y);

    private void watchDisplays() {
        if (mBrokenLibraries)
            return;
        mDisplays = (DisplayManager) getSystemService(Context.DISPLAY_SERVICE);
        mDisplayListener = new DisplayManager.DisplayListener() {
            @Override
            public void onDisplayAdded(int id) {
                findSecondDisplay();
            }

            @Override
            public void onDisplayRemoved(int id) {
                findSecondDisplay();
            }

            @Override
            public void onDisplayChanged(int id) {
                // (Told of every refresh rate and brightness change too.)
                if (mSecondDisplay != null && mSecondDisplay.getDisplayId() == id)
                    sendSecondArea();
            }
        };
        mDisplays.registerDisplayListener(mDisplayListener, null);
        findSecondDisplay();
    }

    private void findSecondDisplay() {
        int own = getWindowManager().getDefaultDisplay().getDisplayId();
        Display found = null;
        // Displays meant for this first, then any other one.
        for (String category : new String[] {DisplayManager.DISPLAY_CATEGORY_PRESENTATION, null})
            for (Display display : mDisplays.getDisplays(category))
                if (found == null && display.getDisplayId() != own && (display.getFlags() & Display.FLAG_PRIVATE) == 0)
                    found = display;
        if (found != null && mSecondDisplay != null && found.getDisplayId() == mSecondDisplay.getDisplayId())
            return;
        hideSecond();
        mSecondDisplay = found;
        if (found != null)
            Log.i(TAG, "second screen: " + found);
        sendSecondArea();
        updateSecond();
    }

    private static float realDpi(DisplayMetrics metrics) {
        // Some devices report nonsense; better unknown then.
        float ratio = metrics.densityDpi > 0 ? metrics.xdpi / metrics.densityDpi : 0;
        return ratio > 0.4f && ratio < 2.5f ? metrics.xdpi : 0;
    }

    private void sendSecondArea() {
        if (mSecondDisplay == null) {
            nativeSecondArea(0, 0, 0, 0, 0, 0, null);
            return;
        }
        DisplayMetrics main = new DisplayMetrics(), second = new DisplayMetrics();
        getWindowManager().getDefaultDisplay().getRealMetrics(main);
        mSecondDisplay.getRealMetrics(second);
        nativeSecondArea(second.widthPixels, second.heightPixels, realDpi(main), realDpi(second),
                main.widthPixels, main.heightPixels, android.os.Build.MODEL);
    }

    // Called on the game's thread: DUAL SCREEN was turned on or off.
    public static void showSecond(final boolean on) {
        final JVPPBActivity activity = (JVPPBActivity) SDLActivity.getContext();
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                activity.mSecondWanted = on;
                activity.updateSecond();
            }
        });
    }

    private void updateSecond() {
        if (!mSecondWanted || !mStarted || mSecondDisplay == null || isFinishing()) {
            hideSecond();
            return;
        }
        if (mSecond != null)
            return;
        try {
            mSecond = new SecondScreen(this, mSecondDisplay);
            mSecond.show();
        } catch (RuntimeException e) {  // (the display just went away, or takes no windows)
            Log.w(TAG, "can't use the second screen: " + e);
            mSecond = null;
            mSecondDisplay = null;
            nativeSecondArea(0, 0, 0, 0, 0, 0, null);
        }
    }

    private void hideSecond() {
        if (mSecond != null) {
            mSecond.dismiss();
            mSecond = null;
        }
    }

    @Override
    protected void onStart() {
        super.onStart();
        mStarted = true;
        updateSecond();
    }

    @Override
    protected void onStop() {
        mStarted = false;
        hideSecond();
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        if (mDisplays != null)
            mDisplays.unregisterDisplayListener(mDisplayListener);
        hideSecond();
        super.onDestroy();
    }

    private static class SecondScreen extends Presentation implements SurfaceHolder.Callback, View.OnTouchListener {
        SecondScreen(Context context, Display display) {
            super(context, display, android.R.style.Theme_Black_NoTitleBar_Fullscreen);
        }

        @Override
        protected void onCreate(Bundle savedInstanceState) {
            super.onCreate(savedInstanceState);
            // Not focusable: the controller's buttons keep going to the
            // game's own window, also after a touch here.
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                                 | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN
                                 | WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS
                                 | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            SurfaceView view = new SurfaceView(getContext());
            view.getHolder().setFormat(PixelFormat.RGBX_8888);
            view.getHolder().addCallback(this);
            view.setOnTouchListener(this);
            setContentView(view);
            view.setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                                       | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                                       | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
        }

        @Override
        public void surfaceCreated(SurfaceHolder holder) {
        }

        @Override
        public void surfaceChanged(SurfaceHolder holder, int format, int w, int h) {
            Log.i(TAG, "second screen's window: " + w + "x" + h);
            nativeSecondSurface(holder.getSurface());
        }

        @Override
        public void surfaceDestroyed(SurfaceHolder holder) {
            nativeSecondSurface(null);  // (returns once nothing draws on it any more)
        }

        @Override
        public boolean onTouch(View v, MotionEvent event) {
            int action = event.getActionMasked(), i = event.getActionIndex();
            if (action == MotionEvent.ACTION_MOVE) {
                for (i = 0; i < event.getPointerCount(); i++)
                    send(v, event, 1, i);
            } else if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
                send(v, event, 0, i);
            } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP) {
                send(v, event, 2, i);
            } else if (action == MotionEvent.ACTION_CANCEL) {
                for (i = 0; i < event.getPointerCount(); i++)
                    send(v, event, 2, i);
            }
            return true;
        }

        private static void send(View v, MotionEvent event, int what, int i) {
            nativeSecondTouch(what, event.getPointerId(i), event.getX(i) / Math.max(1, v.getWidth()),
                              event.getY(i) / Math.max(1, v.getHeight()));
        }
    }

    // Back on the main menu: closes the app's screen as Back does in other
    // apps. Called on the game's thread, which then waits for SDL's quit
    // (sent from onDestroy) and ends the process.
    public static void finishApp() {
        final Activity activity = (Activity) SDLActivity.getContext();
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (!activity.isFinishing())
                    activity.finish();
            }
        });
    }

    // Opens Android's file picker (setup screen). Called on the game's thread.
    public static void pickRom() {
        final Activity activity = (Activity) SDLActivity.getContext();
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                intent.addCategory(Intent.CATEGORY_OPENABLE);
                intent.setType("*/*");
                activity.startActivityForResult(intent, PICK_ROM);
            }
        });
    }

    // The game's rumble (Options -> RUMBLE): the motor on until told off.
    // On is a long buzz that "off" cuts short; marked as a game's, so it
    // follows the phone's media vibration setting.
    public static void rumble(boolean on) {
        Vibrator vibrator = (Vibrator) SDLActivity.getContext().getSystemService(Context.VIBRATOR_SERVICE);
        if (vibrator == null || !vibrator.hasVibrator())
            return;
        if (on)
            vibrator.vibrate(VibrationEffect.createOneShot(2000, VibrationEffect.DEFAULT_AMPLITUDE),
                             new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).build());
        else
            vibrator.cancel();
    }

    // The same on every connected game controller that has a motor (for
    // pads SDL can't rumble itself). Returns whether any has one.
    public static boolean rumblePads(boolean on) {
        boolean found = false;
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice device = InputDevice.getDevice(id);
            if (device == null || device.isVirtual())
                continue;
            int sources = device.getSources();
            if ((sources & InputDevice.SOURCE_GAMEPAD) != InputDevice.SOURCE_GAMEPAD
                && (sources & InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK)
                continue;
            if (Build.VERSION.SDK_INT >= 31) {
                VibratorManager manager = device.getVibratorManager();
                if (manager.getVibratorIds().length == 0)
                    continue;
                found = true;
                if (on)
                    manager.vibrate(CombinedVibration.createParallel(
                        VibrationEffect.createOneShot(2000, VibrationEffect.DEFAULT_AMPLITUDE)));
                else
                    manager.cancel();
            } else {
                Vibrator vibrator = device.getVibrator();
                if (vibrator == null || !vibrator.hasVibrator())
                    continue;
                found = true;
                if (on)
                    vibrator.vibrate(VibrationEffect.createOneShot(2000, VibrationEffect.DEFAULT_AMPLITUDE));
                else
                    vibrator.cancel();
            }
        }
        return found;
    }

    // The picked file is copied into the cache folder and handed to the game
    // as a dropped file; the game deletes the copy after reading it.
    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != PICK_ROM || resultCode != RESULT_OK || data == null || data.getData() == null)
            return;
        final Uri uri = data.getData();
        final File out = new File(getCacheDir(), "jvppbport-rom.gba");
        new Thread(new Runnable() {
            @Override
            public void run() {
                try (InputStream in = getContentResolver().openInputStream(uri);
                     OutputStream os = new FileOutputStream(out)) {
                    byte[] buffer = new byte[1 << 16];
                    long total = 0;
                    int n;
                    while ((n = in.read(buffer)) > 0 && total < MAX_ROM_SIZE) {
                        os.write(buffer, 0, n);
                        total += n;
                    }
                } catch (Exception e) {
                    out.delete();  // the game then says it can't read the file
                }
                SDLActivity.onNativeDropFile(out.getPath());
            }
        }).start();
    }
}
