/* elfrun.c -- minimal ELF32/ARM loader for programs produced by the TCC module.
 *
 * TCC emits a flat ET_EXEC at base 0x10000 with PT_LOAD segments and a
 * PT_DYNAMIC table carrying R_ARM_RELATIVE (and, for non-static globals,
 * R_ARM_ABS32/REL32) relocations.  We map it at an arbitrary 8-byte aligned
 * base, patch the symbol relocations into RELATIVE the same way prime-tcc's
 * ElfTools.patch_shared_relocs did, apply them, flush and return the entry.
 */
#include "nb_elfrun.h"
#include <nbapp.h>

static unsigned rd32(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) |
           ((unsigned)p[3] << 24);
}
static unsigned rd16(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

int nb_elf_load(const unsigned char *img, unsigned size,
                unsigned char **out_mem, unsigned *out_memsize,
                unsigned *out_entry)
{
    unsigned phoff, phentsize, phnum, i, memsize = 0, entry;
    unsigned dyn_off = 0, dyn_size = 0, rel_off = 0, rel_sz = 0, relent = 8;
    unsigned sym_off = 0, syment = 16;
    unsigned char *mem;

    if (!img || size < 52 || img[0] != 0x7f || img[1] != 'E' ||
        img[2] != 'L' || img[3] != 'F')
        return -1;
    if (img[4] != 1 || rd16(img + 18) != 40)
        return -2;                                  /* ELF32 / ARM only */
    phoff = rd32(img + 28);
    phentsize = rd16(img + 42);
    phnum = rd16(img + 44);
    entry = rd32(img + 24);

    for (i = 0; i < phnum; ++i) {
        const unsigned char *ph = img + phoff + i * phentsize;
        if (rd32(ph) == 1) {
            unsigned end = rd32(ph + 8) + rd32(ph + 20);
            if (end > memsize) memsize = end;
        }
    }
    if (!memsize) return -3;
    memsize = (memsize + 7u) & ~7u;
    mem = (unsigned char *)nb_alloc(memsize);
    if (!mem) return -4;
    for (i = 0; i < memsize; ++i) mem[i] = 0;

    for (i = 0; i < phnum; ++i) {
        const unsigned char *ph = img + phoff + i * phentsize;
        unsigned type = rd32(ph);
        if (type == 1) {
            unsigned off = rd32(ph + 4), vaddr = rd32(ph + 8);
            unsigned filesz = rd32(ph + 16);
            unsigned j;
            for (j = 0; j < filesz; ++j) mem[vaddr + j] = img[off + j];
        } else if (type == 2) {
            dyn_off = rd32(ph + 4);
            dyn_size = rd32(ph + 16);
        }
    }
    if (!dyn_off) { nb_free(mem); return -5; }

    for (i = 0; i + 8 <= dyn_size; i += 8) {
        unsigned tag = rd32(img + dyn_off + i);
        unsigned val = rd32(img + dyn_off + i + 4);
        if (tag == 0) break;
        if (tag == 17) rel_off = val;
        else if (tag == 18) rel_sz = val;
        else if (tag == 19) relent = val;
        else if (tag == 6) sym_off = val;
        else if (tag == 11) syment = val;
    }

    for (i = 0; i + 8 <= rel_sz; i += relent) {
        unsigned r_off = rd32(img + rel_off + i);
        unsigned r_info = rd32(img + rel_off + i + 4);
        unsigned type = r_info & 0xffu;
        unsigned sym = r_info >> 8;
        unsigned *w = (unsigned *)(void *)(mem + r_off);
        if (type == 23) {                          /* R_ARM_RELATIVE */
            *w += (unsigned)(uintptr_t)mem;
        } else if ((type == 2 || type == 3) && sym && sym_off) {
            /* R_ARM_ABS32/REL32: fold the symbol value in, then treat as
             * RELATIVE -- exactly what prime-tcc did to the file. */
            unsigned st_value = rd32(img + sym_off + sym * syment + 4);
            *w += st_value + (unsigned)(uintptr_t)mem;
        }
    }

    nb_flush_code(mem, (int)memsize);
    *out_mem = mem;
    *out_memsize = memsize;
    *out_entry = (unsigned)(uintptr_t)mem + entry;
    return 0;
}

int nb_elf_find_log(const unsigned char *mem, unsigned memsize,
                    const unsigned char **out_data, unsigned *out_count,
                    unsigned *out_ring)
{
    unsigned i;
    static const char magic[8] = "PRIMELOG";
    for (i = 0; i + 12 + 32768 <= memsize; ++i) {
        unsigned j;
        for (j = 0; j < 8; ++j)
            if (mem[i + j] != (unsigned char)magic[j]) break;
        if (j == 8) {
            unsigned count = rd32(mem + i + 8);
            *out_ring = i;
            *out_data = mem + i + 12;
            *out_count = count;
            return 1;
        }
    }
    return 0;
}

unsigned nb_elf_read_log(const unsigned char *ring, unsigned ring_size,
                         unsigned count, char *dst, unsigned cap)
{
    unsigned n, start, i;
    (void)ring_size;
    if (!ring || !dst || cap < 2) return 0;
    n = count < 32768u ? count : 32768u;
    start = (count - n) & 32767u;
    if (n > cap - 1) { start += n - (cap - 1); n = cap - 1; start &= 32767u; }
    for (i = 0; i < n; ++i) dst[i] = (char)ring[(start + i) & 32767u];
    dst[n] = 0;
    return n;
}
