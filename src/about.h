/* The About screen and `zerolink about`: version, build, where the project
 * lives, the installed tools and the device. */
#ifndef ZL_ABOUT_H
#define ZL_ABOUT_H

#include <stddef.h>

#define ZL_REPO "github.com/CzarD0mn/ZeroLink"

/* What build-deb.sh calls the build ("test", "rc", "release") in words.
 * Anything else was built from source by hand. */
const char *about_channel(const char *channel);
/* "0.2.0~git20261213.0432.1fde222" -> "0.2.0" */
void about_base_version(const char *version, char *out, size_t n);
/* Settings row: "0.2.0, test build" */
void about_short(char *out, size_t n);
/* The whole text (malloc'd). Asks each tool for its version: up to a few
 * seconds on a CM0. Nothing in it is personal. */
char *about_text(void);

#endif
