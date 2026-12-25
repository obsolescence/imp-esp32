/* host_flashfs.c — the simhfs flash filesystem on the build machine:
 * plain files in a directory (hosttest only). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"

static char flashdir[512] = ".";

void host_flashfs_setdir (const char *dir)
{
strncpy (flashdir, dir, sizeof (flashdir) - 1);
flashdir[sizeof (flashdir) - 1] = 0;
}

static void path_of (const char *name, char *out, size_t n)
{
snprintf (out, n, "%s/%s", flashdir, name);
}

void flashfs_init (void) { }

int flashfs_exists (const char *name)
{
char p[600];
FILE *f;

path_of (name, p, sizeof (p));
f = fopen (p, "rb");
if (f == NULL)
    return 0;
fclose (f);
return 1;
}

int flashfs_read_all (const char *name, char *buf, int bufsize, int *len)
{
char p[600];
FILE *f;
int n;

path_of (name, p, sizeof (p));
f = fopen (p, "rb");
if (f == NULL)
    return -1;
n = (int) fread (buf, 1, (size_t) bufsize - 1, f);
fclose (f);
buf[n] = 0;
if (len != NULL)
    *len = n;
return 0;
}

int flashfs_write (const char *name, const char *data, int len)
{
char p[600];
FILE *f;

path_of (name, p, sizeof (p));
f = fopen (p, "wb");
if (f == NULL)
    return -1;
fwrite (data, 1, (size_t) len, f);
fclose (f);
return 0;
}

int flashfs_list (void (*emit) (const char *name, unsigned long size))
{
static const char *names[] = { "impconfig.simh", "boot.simh", "impcode.simh" };
unsigned i;

for (i = 0; i < 3; i++) {
    char p[600];
    FILE *f;
    long n = 0;

    path_of (names[i], p, sizeof (p));
    f = fopen (p, "rb");
    if (f != NULL) {
        fseek (f, 0, SEEK_END);
        n = ftell (f);
        fclose (f);
        }
    emit (names[i], (unsigned long) n);
    }
return 0;
}

struct flash_file {
    char *data;
    int len;
    int pos;
    };

flash_file_t *flashfs_open (const char *name)
{
char p[600];
FILE *f;
flash_file_t *ff;
long n;

path_of (name, p, sizeof (p));
f = fopen (p, "rb");
if (f == NULL)
    return NULL;
fseek (f, 0, SEEK_END);
n = ftell (f);
fseek (f, 0, SEEK_SET);
ff = (flash_file_t *) malloc (sizeof (flash_file_t));
if (ff == NULL) {
    fclose (f);
    return NULL;
    }
ff->data = (char *) malloc ((size_t) n + 1);
if (ff->data == NULL) {
    free (ff);
    fclose (f);
    return NULL;
    }
ff->len = (int) fread (ff->data, 1, (size_t) n, f);
ff->pos = 0;
fclose (f);
return ff;
}

int flashfs_getline (flash_file_t *f, char *line, int max)
{
int n = 0;

while (f->pos < f->len) {
    char c = f->data[f->pos++];
    if (c == '\n') {
        line[n] = 0;
        return n;
        }
    if (c == '\r')
        continue;
    if (n < (max - 1))
        line[n++] = c;
    }
if (n == 0)
    return -1;
line[n] = 0;
return n;
}

void flashfs_close (flash_file_t *f)
{
if (f != NULL) {
    free (f->data);
    free (f);
    }
}
