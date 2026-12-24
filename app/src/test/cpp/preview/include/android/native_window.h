#ifndef ANDROID_NATIVE_WINDOW_H
#define ANDROID_NATIVE_WINDOW_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ANativeWindow ANativeWindow;

static inline void ANativeWindow_acquire(ANativeWindow *window) {
    (void)window;
}

static inline void ANativeWindow_release(ANativeWindow *window) {
    (void)window;
}

#ifdef __cplusplus
}
#endif

#endif /* ANDROID_NATIVE_WINDOW_H */
