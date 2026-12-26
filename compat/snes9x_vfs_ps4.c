/* Snes9x sur PS4 : enveloppe de libretro-common/vfs/vfs_implementation.c.
 * Ce fichier croit être sur FreeBSD et demande statfs()/fstatfs() (type de disque, lecture seule), que la
 * bibliothèque C d'OpenOrbis ne fournit pas. On les remplace par des versions qui répondent « indisponible » :
 * seule l'information facultative « volume » manque, la lecture et l'écriture des fichiers ne changent pas.
 * (Définir ORBIS pour ce seul fichier changerait la forme de structures partagées avec les autres : à éviter.) */
#include <sys/param.h>
#include <sys/mount.h>
#include <errno.h>
struct statfs { char f_fstypename[16]; unsigned long f_flags; };
#ifndef MNT_RDONLY
#define MNT_RDONLY 1
#endif
static int statfs(const char *chemin, struct statfs *s) { (void)chemin; (void)s; errno = ENOSYS; return -1; }
static int fstatfs(int fd, struct statfs *s) { (void)fd; (void)s; errno = ENOSYS; return -1; }
#include "vfs/vfs_implementation.c"
