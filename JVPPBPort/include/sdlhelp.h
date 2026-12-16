// JVPPBPort: small helpers that give SDL3 calls the meaning their SDL2
// versions had, for the files that draw (lcd.c, platform.c, wallpaper.c).
#ifndef JVPPBPORT_SDLHELP_H
#define JVPPBPORT_SDLHELP_H

#include <SDL3/SDL.h>

// SDL2's SDL_RenderSetLogicalSize: draw to w x h, scaled to fit the output
// with bars (SDL3's letterbox presentation); 0 x 0 turns it off.
static inline void PortSetLogicalSize(SDL_Renderer *renderer, int w, int h)
{
    SDL_SetRenderLogicalPresentation(renderer, w, h,
                                     w > 0 && h > 0 ? SDL_LOGICAL_PRESENTATION_LETTERBOX : SDL_LOGICAL_PRESENTATION_DISABLED);
}

// SDL2's SDL_RenderGetLogicalSize: 0 x 0 when it's off.
static inline void PortGetLogicalSize(SDL_Renderer *renderer, int *w, int *h)
{
    SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;

    if (!SDL_GetRenderLogicalPresentation(renderer, w, h, &mode) || mode == SDL_LOGICAL_PRESENTATION_DISABLED)
        *w = *h = 0;
}

// The biggest texture side the renderer can make (0 if it doesn't say).
static inline int PortMaxTextureSize(SDL_Renderer *renderer)
{
    return (int)SDL_GetNumberProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0);
}

#endif
