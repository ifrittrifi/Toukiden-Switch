/* Uji kelayakan Switch untuk port rekompilasi. Tidak memuat kode atau data game.
   1) memori guest: reservasi 4 GB dan pemetaan di offset alamat modul Vita
   2) thread POSIX + TLS (dipakai lapisan HLE)
   3) konteks OpenGL 4.3 core (dipakai perender)
   Hasil: layar dan sdmc:/toukiden/probe.txt */
#include <switch.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <glad/glad.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <sys/stat.h>

static char rep[16384]; static size_t rn;
static FILE *logf_;
static void say(const char *fmt, ...) {
    char line[512]; va_list a; va_start(a, fmt); vsnprintf(line, sizeof line, fmt, a); va_end(a);
    if (rn + strlen(line) + 2 < sizeof rep) rn += (size_t)snprintf(rep + rn, sizeof rep - rn, "%s\n", line);
    if (logf_) { fprintf(logf_, "%s\n", line); fflush(logf_); }  /* tertulis walau uji berikutnya crash */
}

static void test_system(void) {
    u64 total = 0, used = 0;
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    say("applet type: %d (0 = Application/title override)", (int)appletGetAppletType());
    say("memori total %llu MB, terpakai %llu MB", (unsigned long long)(total >> 20), (unsigned long long)(used >> 20));
    u64 lo = 0, size = 0;
    while (size < (1024ull << 20)) {  /* heap tambahan yang bisa dialokasikan */
        void *p = malloc(64 << 20); if (!p) break;
        *(void **)p = (void *)(uintptr_t)lo; lo = (u64)(uintptr_t)p; size += 64 << 20;
    }
    say("malloc berhasil: %llu MB (uji berhenti di 1024)", (unsigned long long)(size >> 20));
    while (lo) { void *p = (void *)(uintptr_t)lo; lo = (u64)(uintptr_t)*(void **)p; free(p); }
}

static void test_guest_memory(void) {
    say("-- memori guest");
    bool hinted = envIsSyscallHinted(0x73) && envIsSyscallHinted(0x77) && envIsSyscallHinted(0x78);
    Handle self = envGetOwnProcessHandle();
    say("syscall code memory: %s, handle proses: %s", hinted ? "ya" : "TIDAK", self != INVALID_HANDLE ? "ada" : "TIDAK ADA");
    if (!hinted || self == INVALID_HANDLE) return;

    const size_t span = 1ull << 32, block = 64 << 20;
    virtmemLock();
    u8 *base = virtmemFindAslr(span, 0);
    VirtmemReservation *rv = base ? virtmemAddReservation(base, span) : NULL;
    virtmemUnlock();
    say("reservasi 4 GB: %s (%p)", rv ? "BERHASIL" : "GAGAL", (void *)base);
    if (!rv) return;

    u8 *src = memalign(0x1000, block);
    if (!src) { say("alokasi sumber gagal"); goto out; }
    const u64 dst = (u64)(uintptr_t)base + 0x81000000ull;  /* alamat modul game di Vita */
    Result rc = svcMapProcessCodeMemory(self, dst, (u64)(uintptr_t)src, block);
    say("map 64 MB di +0x81000000: rc=0x%x", rc);
    if (R_SUCCEEDED(rc)) {
        rc = svcSetProcessMemoryPermission(self, dst, block, Perm_Rw);
        say("set izin RW: rc=0x%x", rc);
        if (R_SUCCEEDED(rc)) {
            volatile u32 *w = (volatile u32 *)(uintptr_t)dst;
            for (size_t i = 0; i < block / 4; i += 1024) w[i] = (u32)i ^ 0xA5A5A5A5u;
            size_t bad = 0;
            for (size_t i = 0; i < block / 4; i += 1024) bad += w[i] != ((u32)i ^ 0xA5A5A5A5u);
            say("tulis/baca memori guest: %s", bad ? "SALAH" : "BERHASIL");
        }
        rc = svcUnmapProcessCodeMemory(self, dst, (u64)(uintptr_t)src, block);
        say("unmap: rc=0x%x", rc);
        if (R_SUCCEEDED(rc)) free(src);
    } else free(src);
out:
    virtmemLock(); virtmemRemoveReservation(rv); virtmemUnlock();
}

static __thread int tls_v;
static void *worker(void *p) { tls_v = (int)(intptr_t)p; svcSleepThread(1000000); return (void *)(intptr_t)(tls_v == (int)(intptr_t)p); }
static void test_threads(void) {
    say("-- thread");
    pthread_t t[48]; int made = 0, ok = 0;
    for (int i = 0; i < 48; i++) { if (pthread_create(&t[i], NULL, worker, (void *)(intptr_t)(i + 1))) break; made++; }
    for (int i = 0; i < made; i++) { void *r = NULL; pthread_join(t[i], &r); ok += (int)(intptr_t)r; }
    say("thread dibuat %d/48 (game memakai sekitar 60), TLS benar %d", made, ok);
}

static void test_gl(void) {
    say("-- OpenGL");
    EGLDisplay d = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, NULL, NULL)) { say("eglInitialize gagal"); return; }
    eglBindAPI(EGL_OPENGL_API);
    const EGLint ca[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
                          EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8, EGL_NONE };
    EGLConfig cfg; EGLint n = 0;
    eglChooseConfig(d, ca, &cfg, 1, &n);
    if (!n) { say("tidak ada config EGL"); eglTerminate(d); return; }
    EGLSurface s = eglCreateWindowSurface(d, cfg, nwindowGetDefault(), NULL);
    const EGLint xa[] = { EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,
                          EGL_CONTEXT_MAJOR_VERSION_KHR, 4, EGL_CONTEXT_MINOR_VERSION_KHR, 3, EGL_NONE };
    EGLContext c = eglCreateContext(d, cfg, EGL_NO_CONTEXT, xa);
    if (!c || !eglMakeCurrent(d, s, s, c)) say("konteks GL 4.3 core GAGAL (0x%x)", eglGetError());
    else {
        gladLoadGL();
        say("GL_VERSION: %s", (const char *)glGetString(GL_VERSION));
        say("GL_RENDERER: %s", (const char *)glGetString(GL_RENDERER));
        GLint v = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &v); say("max tekstur: %d", v);
        glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &v); say("max SSBO: %d", v);
        glGetIntegerv(GL_MAX_IMAGE_UNITS, &v); say("max image unit: %d", v);
        GLint ne = 0; glGetIntegerv(GL_NUM_EXTENSIONS, &ne);
        const char *want[] = { "GL_ARB_fragment_shader_interlock", "GL_EXT_shader_framebuffer_fetch",
                               "GL_ARB_texture_barrier", "GL_ARB_buffer_storage", "GL_ARB_get_program_binary" };
        for (int w = 0; w < 5; w++) {
            int found = 0;
            for (GLint i = 0; i < ne && !found; i++) found = !strcmp((const char *)glGetStringi(GL_EXTENSIONS, i), want[w]);
            say("%s: %s", want[w], found ? "ada" : "tidak");
        }
    }
    eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (c) eglDestroyContext(d, c);
    if (s) eglDestroySurface(d, s);
    eglTerminate(d);
}

int main(void) {
    mkdir("sdmc:/toukiden", 0777);
    logf_ = fopen("sdmc:/toukiden/probe.txt", "w");
    say("Toukiden probe 0.1");
    test_system();
    test_guest_memory();
    test_threads();
    test_gl();
    say("SELESAI");
    if (logf_) { fclose(logf_); logf_ = NULL; }

    consoleInit(NULL);
    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    printf("%s\nTersimpan di sdmc:/toukiden/probe.txt\nTombol + untuk keluar.\n", rep);
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        consoleUpdate(NULL);
    }
    consoleExit(NULL);
    return 0;
}
