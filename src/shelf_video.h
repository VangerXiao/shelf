#ifndef SHELF_VIDEO_H
#define SHELF_VIDEO_H

#include <stdbool.h>
#include <stddef.h>

/* Launch the foreground MPEG-1 video player for an absolute file path.
 * Stops music playback, suspends UI rendering while the child owns the
 * framebuffer and returns true when the player ran and exited cleanly. */
bool shelf_video_launch(const char * path);
bool shelf_video_is_supported(const char * path);

/* Start a background helper that writes one preview frame to out. Returns the
 * child PID, or -1 if it could not be started. The caller owns the child. */
int shelf_video_thumb_start(const char * path, const char * out,
                            int width, int height);

#endif
