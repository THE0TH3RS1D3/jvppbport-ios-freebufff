# Builds Jonnisvibes PPB Port for PC, Android and iOS. The game's data is not part of
# this repository: the program asks for your own ROM the first time it starts.
# See docs/BUILDING.md.
#
#   make          Linux version: build-JVPPBPort/jvppbport
#   make win      Windows version (MinGW-w64): build-JVPPBPort-win/JVPPBPort.exe
#   make android  Android test version: build-JVPPBPort-android/JVPPBPort.apk
#   make ios      iOS Simulator build (macOS with Xcode): build-JVPPBPort-ios/DerivedData
#   make ios-ipa  unsigned iOS device .ipa (macOS with Xcode): build-JVPPBPort-ios/JVPPBPort-unsigned.ipa
#   make release  the Windows zips and the Android release .apk in release/
#   make clean    removes all of these

IOS_DESTINATION ?= generic/platform=iOS Simulator

.PHONY: all linux win android android-release ios ios-ipa release preproc clean
all: linux

# pret's preproc converts the game's text strings (see JVPPBPort/Makefile).
preproc:
	$(MAKE) -C tools/preproc

linux: preproc
	$(MAKE) -f JVPPBPort/Makefile PREGEN=1

win: preproc
	$(MAKE) -f JVPPBPort/Makefile PREGEN=1 WINDOWS=1

android: preproc
	$(MAKE) -f JVPPBPort/Makefile PREGEN=1 ANDROID=1

android-release: preproc
	$(MAKE) -f JVPPBPort/Makefile PREGEN=1 ANDROID=1 RELEASE=1

# The iOS app is an Xcode project (JVPPBPort/ios/JVPPBPort.xcodeproj). Its
# Run Script phases download and build SDL3 and build the core library the
# first time. For a device, open the project in Xcode, pick your Team and
# run on the phone (see docs/BUILDING.md).
ios:
	xcodebuild -project JVPPBPort/ios/JVPPBPort.xcodeproj -scheme JVPPBPort \
	    -configuration Debug -destination '$(IOS_DESTINATION)' \
	    -derivedDataPath build-JVPPBPort-ios/DerivedData build

# Unsigned device build packed as an IPA, for GitHub Actions
# (.github/workflows/ios.yml) and for sideloading tools such as AltStore or
# Sideloadly, which sign the app with your own Apple ID.
ios-ipa:
	xcodebuild -project JVPPBPort/ios/JVPPBPort.xcodeproj -scheme JVPPBPort \
	    -configuration Release -destination 'generic/platform=iOS' \
	    -derivedDataPath build-JVPPBPort-ios/DerivedData \
	    CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO CODE_SIGN_IDENTITY="" \
	    build
	rm -rf build-JVPPBPort-ios/Payload build-JVPPBPort-ios/JVPPBPort-unsigned.ipa
	mkdir -p build-JVPPBPort-ios/Payload
	cp -R build-JVPPBPort-ios/DerivedData/Build/Products/Release-iphoneos/JVPPBPort.app \
	    build-JVPPBPort-ios/Payload/JVPPBPort.app
	cd build-JVPPBPort-ios && zip -qry JVPPBPort-unsigned.ipa Payload

release: win android-release
	python3 JVPPBPort/tools/releasezip.py release

clean:
	rm -rf build-JVPPBPort build-JVPPBPort-win build-JVPPBPort-android build-JVPPBPort-ios release
	$(MAKE) -C tools/preproc clean
