#ifndef SHELF_DLNA_MEDIA_H
#define SHELF_DLNA_MEDIA_H

#include <stdbool.h>
#include <stddef.h>

/* Complete a DLNA cast download before it is handed to the player.
 *
 * dmrd forwards the controller's standard set_meta fields, but NetEase's media
 * URLs carry no tags, no cover and no lyrics.  This downloads the controller's
 * albumArtURI to the folder cover sidecar, looks up synced lyrics (NetEase's
 * plain-HTTP lyric API, matched by title/artist), writes the matching .lrc
 * sidecar, and for MP3 prepends an ID3v2.3 tag with title/artist/album, the
 * APIC cover and the USLT lyrics so Shelf's existing tag/cover/lyrics code sees
 * them exactly like a local file's tags. */
bool shelf_dlna_media_prepare(const char * audio_path,
                              const char * title,
                              const char * artist,
                              const char * album,
                              const char * art_uri,
                              const char * cover_path);

#endif
