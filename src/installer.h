/* Install Pat and the modems with the helper scripts in scripts/.
 * They need root (apt, /usr/local), so they run on the plain terminal,
 * outside the UI, where sudo can ask for a password. */
#ifndef ZL_INSTALLER_H
#define ZL_INSTALLER_H

#include <stddef.h>

typedef struct {
    const char *key, *title, *script, *binary, *note;
    const char *arg; /* passed to the script when run on its own, or NULL */
} component_t;

#define COMPONENT_COUNT 7
extern const component_t COMPONENTS[COMPONENT_COUNT];

int component_by_key(const char *key);
int component_installed(int i); /* 1/0, or -1 for setup steps with no binary */

/* The Hamlib that `zerolink install hamlib-latest` (install-hamlib.sh
 * --latest) installs: this version or newer, and it must have the models of
 * the QRP Labs QMX and Xiegu X6200 profiles. Keep in step with HAMLIB_VERSION
 * and HAMLIB_REQUIRED_MODELS in scripts/versions.env (tests check). */
#define HAMLIB_LATEST "4.7.2"
#define HAMLIB_MUST_COUNT 2
extern const char *const HAMLIB_MUST[HAMLIB_MUST_COUNT]; /* radio ids */

/* The installed Hamlib: 2 = HAMLIB_LATEST or newer with every HAMLIB_MUST
 * model, 1 = has them but is older, 0 = lacks one, -1 = no rigctld. A short
 * summary goes in out (may be NULL): "4.7.2", "4.6.2", "4.5.5, no QMX X6200",
 * "missing". */
int hamlib_check(char *out, size_t n);
/* Compare dotted versions ("4.10" > "4.7.2"): <0, 0, >0. */
int version_cmp(const char *a, const char *b);
/* Run the scripts for keys ("all" or component keys), attached to the
 * terminal. Returns the exit status. */
int install_run(const char *const keys[], int nkeys);
/* logs/install-<what>.log: the output of the last `install <what>` run. */
void install_log_path(const char *what, char *out, size_t n);

#endif
