/* Plex6 skin. SPDX-License-Identifier: GPL-3.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <wincodec.h>
#include "skin.h"

uint32_t skin_background[540][960];
uint32_t skin_night[540][960];
uint32_t skin_tile[5][104][176];
uint32_t skin_wordmark[BRAND_H][BRAND_W];
uint32_t skin_player_wordmark[PLAYER_H][PLAYER_W];

enum { SUNSET = 101, ARTWORK = 102, MARK = 103, NIGHT = 105, REF_WIDTH = 2688, REF_HEIGHT = 1512 };

/* Only the individual illustrations in the reference sheet are drawn.
 * The first region ends before its progress indicator. Insets keep the
 * reference's rounded corners and focus outline outside the sampled area. */
static const WICRect illustrations[] = {
    {358, 659, 418, 221},
    {871, 645, 418, 276},
    {1388, 661, 406, 244},
    {1900, 662, 406, 244},
    {978, 124, 1630, 964}
};

#define TRY(expr) do { if (FAILED(expr)) goto done; } while (0)

static int paint(IWICImagingFactory *factory, IWICBitmapSource *image,
                 WICRect rect, int w, int h, void *pixels) {
    IWICBitmapClipper *clip = NULL;
    IWICBitmapScaler *scale = NULL;
    IWICBitmapSource *bgra = NULL;
    int ok = 0;
    if (rect.Width * h > rect.Height * w) {
        int width = MulDiv(rect.Height, w, h);
        rect.X += (rect.Width - width) / 2;
        rect.Width = width;
    } else {
        int height = MulDiv(rect.Width, h, w);
        rect.Y += (rect.Height - height) / 2;
        rect.Height = height;
    }
    TRY(IWICImagingFactory_CreateBitmapClipper(factory, &clip));
    TRY(IWICBitmapClipper_Initialize(clip, image, &rect));
    TRY(IWICImagingFactory_CreateBitmapScaler(factory, &scale));
    TRY(IWICBitmapScaler_Initialize(scale, (IWICBitmapSource *)clip, w, h,
                                   WICBitmapInterpolationModeFant));
    TRY(WICConvertBitmapSource(&GUID_WICPixelFormat32bppBGRA, (IWICBitmapSource *)scale, &bgra));
    TRY(IWICBitmapSource_CopyPixels(bgra, NULL, w * 4, w * h * 4, pixels));
    ok = 1;
done:
    if (bgra) IWICBitmapSource_Release(bgra);
    if (scale) IWICBitmapScaler_Release(scale);
    if (clip) IWICBitmapClipper_Release(clip);
    return ok;
}

static int load_sheet(IWICImagingFactory *factory, int id) {
    HMODULE exe = GetModuleHandleW(NULL);
    HRSRC resource = FindResourceW(exe, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10)); /* RT_RCDATA */
    if (!resource) return 0;
    DWORD size = SizeofResource(exe, resource);
    HGLOBAL handle = LoadResource(exe, resource);
    BYTE *bytes = handle ? LockResource(handle) : NULL;
    if (!bytes || !size || size > 16 * 1024 * 1024) return 0;

    IWICStream *stream = NULL;
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    UINT width, height;
    int ok = 0;
    TRY(IWICImagingFactory_CreateStream(factory, &stream));
    TRY(IWICStream_InitializeFromMemory(stream, bytes, size));
    TRY(CoCreateInstance(id == NIGHT ? &CLSID_WICPngDecoder : &CLSID_WICJpegDecoder, NULL, CLSCTX_INPROC_SERVER,
                         &IID_IWICBitmapDecoder, (void **)&decoder));
    TRY(IWICBitmapDecoder_Initialize(decoder, (IStream *)stream, WICDecodeMetadataCacheOnDemand));
    TRY(IWICBitmapDecoder_GetFrame(decoder, 0, &frame));
    TRY(IWICBitmapFrameDecode_GetSize(frame, &width, &height));
    if (!width || !height || width > 8192 || height > 8192 || width * height > 16777216) goto done;

    IWICBitmapSource *image = (IWICBitmapSource *)frame;
    if (id == NIGHT) {
        ok = paint(factory, image, (WICRect){0, 0, (int)width, (int)height}, 960, 540, skin_night);
        goto done;
    }
    if (id == MARK) {
        // Draw the supplied wordmark in its original aspect at both TV sizes.
        if (width != REF_WIDTH || height != REF_HEIGHT) goto done;
        WICRect word = {344, 294, 2002, 924};
        ok = paint(factory, image, word, BRAND_W, BRAND_H, skin_wordmark)
          && paint(factory, image, word, PLAYER_W, PLAYER_H, skin_player_wordmark);
        goto done;
    }
    if (id == SUNSET && !paint(factory, image, (WICRect){0, 0, (int)width, (int)height},
                                960, 540, skin_background)) goto done;
    for (int i = id == SUNSET ? 4 : 0; i < (id == SUNSET ? 5 : 4); ++i) {
        WICRect rect = illustrations[i];
        rect.X = MulDiv(rect.X, width, REF_WIDTH);
        rect.Y = MulDiv(rect.Y, height, REF_HEIGHT);
        rect.Width = MulDiv(rect.Width, width, REF_WIDTH);
        rect.Height = MulDiv(rect.Height, height, REF_HEIGHT);
        if (!paint(factory, image, rect, 176, 104, skin_tile[i])) goto done;
    }
    ok = 1;
done:
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (decoder) IWICBitmapDecoder_Release(decoder);
    if (stream) IWICStream_Release(stream);
    return ok;
}
#undef TRY

int skin_load(void) {
    static int ready;
    if (ready) return 1;
    HRESULT co = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(co) && co != RPC_E_CHANGED_MODE) return 0;
    IWICImagingFactory *factory = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                   &IID_IWICImagingFactory, (void **)&factory))) {
        ready = load_sheet(factory, SUNSET) && load_sheet(factory, ARTWORK)
             && load_sheet(factory, MARK) && load_sheet(factory, NIGHT);
        IWICImagingFactory_Release(factory);
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return ready;
}
