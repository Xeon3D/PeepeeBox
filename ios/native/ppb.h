/*
 * PeepeeBox for iOS - what the app (ios/app) calls in the emulator library.
 * Plain C, so the UIKit side needs nothing else of the emulator.
 */
#ifndef PPB_H
#define PPB_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define PPB_API __attribute__((visibility("default")))

/* dir: the app's Documents folder (86box.cfg, nvr/, roms/, images). 0 = ok,
   1 = the emulator would not start, 2 = no ROMs in dir/roms. */
PPB_API int  ppb_init(const char *dir);
PPB_API void ppb_start(void);
PPB_API void ppb_stop(void);
PPB_API void ppb_pause(int paused);
PPB_API int  ppb_is_running(void);
PPB_API int  ppb_speed(void); /* percent of real time */
PPB_API void ppb_hard_reset(void);

/* x, y: 0..1 across the picture; down: finger on the glass. */
PPB_API void ppb_touch(float x, float y, int down);
/* A line on the funworld I/O card: 3 = a 1.00 EUR coin, 6 = the Setup button. */
PPB_API void ppb_pulse(int line);

/* What an image file is, read out of the image. Returns 1 if it is a Photo
   Play image. label: "IGO 7 GR"; note: why it may not run (or empty). */
PPB_API int  ppb_identify(const char *path, char *label, size_t lsz, char *note, size_t nsz);
/* Make this image the cabinet's disk. Before ppb_start, or while it runs. */
PPB_API void ppb_select(const char *path);

/* The newest frame, as 32-bit BGRX pixels. Returns 1 and fills the rest if a
   frame newer than *seq is there (*seq is updated); the pixels stay valid until
   ppb_frame_unlock(). Returns 0, with nothing locked, otherwise. */
PPB_API int  ppb_frame_lock(unsigned *seq, const uint32_t **pixels, int *w, int *h);
PPB_API void ppb_frame_unlock(void);

#ifdef __cplusplus
}
#endif
#endif
