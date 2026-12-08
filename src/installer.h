/* Install Pat and the modems with the helper scripts in scripts/.
 * They need root (apt, /usr/local), so they run on the plain terminal,
 * outside the UI, where sudo can ask for a password. */
#ifndef ZL_INSTALLER_H
#define ZL_INSTALLER_H

typedef struct {
    const char *key, *title, *script, *binary, *note;
} component_t;

#define COMPONENT_COUNT 6
extern const component_t COMPONENTS[COMPONENT_COUNT];

int component_by_key(const char *key);
int component_installed(int i); /* 1/0, or -1 for setup steps with no binary */
/* Run the scripts for keys ("all" or component keys), attached to the
 * terminal. Returns the exit status. */
int install_run(const char *const keys[], int nkeys);

#endif
