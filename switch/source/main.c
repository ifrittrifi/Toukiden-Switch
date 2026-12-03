/* Penampil model uji untuk Switch (homebrew). Bukan port game.
 * Membaca sdmc:/toukiden/model.obj; tanpa file itu tampil bentuk uji. */
#include <switch.h>
#include "render.h"

static Vec test_v[] = { {0, 1, 0}, {-1, -1, 1}, {1, -1, 1}, {0, -1, -1} };
static int test_f[][3] = { {0, 1, 2}, {0, 2, 3}, {0, 3, 1}, {1, 3, 2} };

int main(void)
{
    Model file, test = { test_v, test_f, 4, 4 };
    const Model *model = model_load(&file, "sdmc:/toukiden/model.obj")
                             ? &file : &test;
    Framebuffer fb;
    PadState pad;
    float yaw = 0, pitch = 0, zoom = 1;

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    framebufferCreate(&fb, nwindowGetDefault(), WIDTH, HEIGHT,
                      PIXEL_FORMAT_RGBA_8888, 2);
    framebufferMakeLinear(&fb);

    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        HidAnalogStickState left = padGetStickPos(&pad, 0);
        HidAnalogStickState right = padGetStickPos(&pad, 1);
        yaw += 0.01f + left.x / 32767.0f * 0.05f;
        pitch += left.y / 32767.0f * 0.03f;
        zoom += right.y / 32767.0f * 0.02f;
        if (zoom < 0.2f) zoom = 0.2f;
        if (zoom > 4.0f) zoom = 4.0f;

        u32 stride;
        u32 *buf = framebufferBegin(&fb, &stride);
        render(model, buf, stride / sizeof(u32), yaw, pitch, zoom);
        framebufferEnd(&fb);
    }

    framebufferClose(&fb);
    if (model == &file) model_free(&file);
    return 0;
}
