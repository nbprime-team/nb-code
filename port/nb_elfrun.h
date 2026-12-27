/* elfrun.h -- run a TCC-produced ELF32 (ARM) inside the current process. */
#ifndef ELFRUN_H
#define ELFRUN_H

/* Load `img` (a TCC output file) into memory, relocate it, flush the caches
 * and return the loaded image and entry address.  Returns 0 on success.
 * The block is allocated with nb_alloc() and owned by the caller. */
int nb_elf_load(const unsigned char *img, unsigned size,
                unsigned char **out_mem, unsigned *out_memsize,
                unsigned *out_entry);

/* Find the runtime's PRIMELOG ring inside a loaded image.  Returns 0 if the
 * image has no runtime.  `*count` is the byte count, `*data` the ring. */
int nb_elf_find_log(const unsigned char *mem, unsigned memsize,
                    const unsigned char **out_data, unsigned *out_count,
                    unsigned *out_ring);

/* Copy up to `cap` bytes of the ring's current text into `dst` (NUL
 * terminated).  Returns the number of bytes copied. */
unsigned nb_elf_read_log(const unsigned char *ring, unsigned ring_size,
                         unsigned count, char *dst, unsigned cap);

#endif
