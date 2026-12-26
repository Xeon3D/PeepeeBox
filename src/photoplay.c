/*
 * PeepeeBox   A fork of 86Box that emulates the funworld Photo Play / I.G.O.
 *             arcade kiosk hardware, including its protection token.
 *
 *             The fixed Photo Play machine profile.
 *
 *             86Box is a general-purpose PC emulator: the user picks a
 *             motherboard, a CPU, a video card, a sound card and a set of
 *             drives, and the config file records that choice.  PeepeeBox is
 *             not general-purpose.  It emulates one cabinet -- nothing about
 *             the machine is chosen by hand.
 *
 *             Photo Play / I.G.O.:
 *                 Zida Tomato 4DPS (SiS 496), Intel iDX4 at 100 MHz, 16 MB
 *                 3M MicroTouch TouchPen on COM3, IRQ 4 (IRQ 3 with fun.link)
 *                 the Photo Play protection dongle on LPT1
 *                 Cirrus Logic CL-GD5480, ESS ES1688 AudioDrive, and one IDE
 *                 disk -- HardDisk.img, next to the executable.
 *
 *             Every one of those is what the real cabinets shipped, and any
 *             deviation is a bug rather than a preference -- a different video
 *             card gets the wrong VESA modes, a different sound card gets no
 *             sound at all, and moving the touchscreen off COM3 makes touch
 *             input silently stop working while everything else still appears
 *             to run.  That last failure in particular cost real debugging
 *             time, which is a good argument for not letting it be
 *             configurable.
 *
 *             This is applied at the end of config_load() rather than by
 *             changing the load_*() defaults, because defaults only apply when
 *             a key is absent.  Stamping the profile after the whole file has
 *             been parsed means a stale, hand-edited or copied-in 86box.cfg
 *             cannot produce a machine that is not a Photo Play cabinet.
 *
 * Authors:    The HUEG PP team.
 *
 *             Released under the GNU General Public License version 2 or
 *             later.  See COPYING for more information.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <wchar.h>
#define HAVE_STDARG_H
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/timer.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/path.h>
#include <86box/plat.h>
#include <86box/machine.h>
#include <86box/mem.h>
#include <86box/nvr.h>
#include <86box/video.h>
#include <86box/sound.h>
#include <86box/midi.h>
#include <86box/snd_mpu401.h>
#include <86box/mouse.h>
#include <86box/keyboard.h>
#include <86box/gameport.h>
#include <86box/serial.h>
#include <86box/lpt.h>
#include <86box/char.h>
#include <86box/hdd.h>
#include <86box/scsi_device.h>
#include <86box/cdrom.h>
#include <86box/fdd.h>
#include <86box/thread.h>
#include <86box/network.h>
#include <86box/ui.h>
#include <86box/photoplay.h>
#include <shathree.h>
#include "cpu.h"

/* The real images all use 63 sectors per track and 16 heads; their MBRs and
   FAT16 boot records were written under that geometry, and PTS-DOS still does
   CHS addressing, so it is not a free choice.  Cylinders are whatever the image
   size gives.  86Box's own hdd_image_calc_chs() arrives at 63/16 for every size
   in this range anyway, but it rounds the image down to whole megabytes first,
   which would leave the tail of a 3.0 GB image unaddressable. */
#define PP_SPT 63
#define PP_HPC 16

static void
pp_profile_log(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    pclog_ex(fmt, ap);
    va_end(ap);
}

/* Pin the motherboard, CPU and RAM: a 486 on a Zida Tomato 4DPS, which is what every
   Photo Play / I.G.O. cabinet is. */
static void
pp_apply_machine(void)
{
    const char *machine_nm  = PHOTOPLAY_MACHINE;
    const char *cpu_family  = PHOTOPLAY_CPU_FAMILY;
    const int   cpu_speed   = PHOTOPLAY_CPU_SPEED;
    const int   memory_size = PHOTOPLAY_MEM_SIZE;

    machine = machine_get_machine_from_internal_name((char *) machine_nm);
    if (machine < 0)
        fatal("PeepeeBox: the %s machine is missing from this build\n", machine_nm);

    cpu_f = cpu_get_family(cpu_family);
    if (cpu_f == NULL)
        fatal("PeepeeBox: the %s CPU family is missing from this build\n", cpu_family);

    /* Pick the wanted part out of the family.  Matching on the speed rather
       than on a hardcoded index keeps this correct if the table gains entries. */
    cpu = 0;
    while (cpu_f->cpus[cpu].cpu_type && (cpu_f->cpus[cpu].rspeed != cpu_speed))
        cpu++;
    if (!cpu_f->cpus[cpu].cpu_type)
        fatal("PeepeeBox: no %d Hz part in the %s family\n", cpu_speed, cpu_family);
    cpu_s = (CPU *) &cpu_f->cpus[cpu];

    /* Both parts have an on-die FPU; the games use it. */
    fpu_type      = fpu_get_type(cpu_f, cpu, "internal");
    fpu_softfloat = 0;

    cpu_waitstates           = 0;
#ifdef USE_DYNAREC
    cpu_use_dynarec          = 1;
#else
    cpu_use_dynarec          = 0; /* built without the recompiler (iOS) */
#endif
    cpu_override             = 0;
    cpu_override_interpreter = 0;

    mem_size = memory_size;

    pp_profile_log("PP: board %s, %s at %d Hz, %d KB\n", machine_nm, cpu_family,
                   cpu_speed, memory_size);

    /* The cabinets have no battery-backed clock worth honouring and the games
       do not care what year it is, so follow the host clock. */
    time_sync = TIME_SYNC_ENABLED;
}

/* Pin the video and sound cards. */
static void
pp_apply_video_sound(void)
{
    gfxcard[0] = video_get_video_from_internal_name(PHOTOPLAY_GFXCARD);
    if (!gfxcard[0])
        fatal("PeepeeBox: the " PHOTOPLAY_GFXCARD " video card is missing from this build\n");
    for (int i = 1; i < GFXCARD_MAX; i++)
        gfxcard[i] = 0;

    sound_card_current[0] = sound_card_get_from_internal_name(PHOTOPLAY_SNDCARD);
    if (!sound_card_current[0])
        fatal("PeepeeBox: the " PHOTOPLAY_SNDCARD " sound card is missing from this build\n");
    for (int i = 1; i < SOUND_CARD_MAX; i++)
        sound_card_current[i] = 0;

    /* No MIDI anywhere in the cabinet. */
    midi_output_device_current = 0;
    midi_input_device_current  = 0;
    mpu401_standalone_enable   = 0;
}

/* Pin the input devices: a PS/2 keyboard the cabinet does not have but the BIOS
   expects, and the MicroTouch touchscreen, which is the only thing a player
   ever touches. */
static void
pp_apply_input(void)
{
    keyboard_type = KEYBOARD_TYPE_PS2;

    /* No mouse: the games drive the touchscreen directly and a second pointing
       device only confuses the guest. */
    mouse_type  = 0;
    tablet_type = tablet_get_from_internal_name((char *) photoplay_touchscreen());
    if (!tablet_type)
        fatal("PeepeeBox: the %s touchscreen is missing from this build\n",
              photoplay_touchscreen());

    /* The serial port is a device config option rather than a global, so the
       cabinet's COM3 has to be stamped into the ini that the settings UI would
       otherwise have written -- but only when nothing has chosen one yet.  Doing
       it unconditionally would mean the Touchscreen dialog could never move the
       port, and the move would look like it had simply been ignored. */
    {
        const device_t *dev = tablet_get_device(tablet_type);

        if ((dev != NULL) && (config_get_int((char *) dev->name, "port", -1) < 0))
            config_set_int((char *) dev->name, "port", PHOTOPLAY_TABLET_PORT);

        /* Up to 1.10.1 the Touchscreen dialog had an interrupt box of its own,
           stored as [Photo Play] touch_irq, beside the IRQ in the device's Options
           -- two knobs for one line.  Only the device's is left.  A value set in
           the old box moves across once, into the part that is fitted, unless that
           already names one; then the old key goes, so there is one answer.
           Dropping it instead would move a rig's touchscreen back to the automatic
           interrupt, and a wrong interrupt fails silently. */
        const int old_irq = config_get_int(PHOTOPLAY_SECTION, "touch_irq", 0);

        if (old_irq > 0) {
            if ((dev != NULL) && (config_get_int((char *) dev->name, "irq", -1) < 0))
                config_set_int((char *) dev->name, "irq", old_irq);
            config_delete_var(PHOTOPLAY_SECTION, "touch_irq");
        }
    }

    for (int i = 0; i < GAMEPORT_MAX; i++)
        joystick_type[i] = 0;
}

/* Pin the ports: COM1-3 present because the touchscreen sits on COM3, the
   optional modem on COM4, and the protection dongle on LPT1. */
static void
pp_apply_ports(void)
{
    for (int i = 0; i < SERIAL_MAX; i++) {
        com_ports[i].enabled = (i < 3);
        com_ports[i].device  = 0;
    }

    /* The interrupt the touchscreen will really be on: the port's automatic one,
       unless its Options name another -- a wrong one fails without a word, so the
       log says which. */
    {
        const device_t *ts  = tablet_get_device(tablet_type);
        const int       ovr = (ts != NULL) ? config_get_int((char *) ts->name, "irq", -1) : -1;

        pp_profile_log("PP: COM3 touchscreen: %s (0x%04X, IRQ %d%s)\n",
                       photoplay_touchscreen(), COM3_ADDR,
                       (ovr >= 0) ? ovr : photoplay_com3_irq(),
                       (ovr >= 0) ? ", from its options" : "");
    }

    /* COM4 exists only when a modem is fitted.  An empty port would be harmless
       in itself, but the cabinet's own NET.CFG puts the modem at 0x2E8 on IRQ 10,
       and an idle UART sitting on IRQ 10 is not what the machine was.

       photoplay_modem() has already dropped a name this build does not have, so
       the lookup here cannot fail. */
    const char *modem_name = photoplay_modem();

    if (modem_name[0] != '\0') {
        com_ports[PHOTOPLAY_MODEM_PORT].enabled = 1;
        com_ports[PHOTOPLAY_MODEM_PORT].device  = char_get_from_internal_name(modem_name, DEVICE_COM);
        pp_profile_log("PP: COM4 modem: %s (0x%04X, IRQ %d)\n", modem_name,
                       COM4_ADDR, photoplay_com4_irq());
    }

    /* COM1 is the port nothing else in the cabinet uses -- COM3 is the
       touchscreen and COM4 the modem -- and it is where fun.link goes.  Not a
       guess: every release that carries the link driver opens it with funworld's
       port index 1, which their own table maps to 0x3F8 on IRQ 4, at 115200.
       See docs/research/34-funlink.md.

       The port itself exists either way, because the cabinets had it; the
       adapter is what is optional. */
    if (photoplay_funlink_enabled()) {
        com_ports[PHOTOPLAY_FUNLINK_PORT].device = char_get_from_internal_name(PHOTOPLAY_FUNLINK,
                                                                              DEVICE_COM);
        if (!com_ports[PHOTOPLAY_FUNLINK_PORT].device)
            fatal("PeepeeBox: the %s device is missing from this build\n", PHOTOPLAY_FUNLINK);
        pp_profile_log("PP: COM1 fun.link (0x%04X, IRQ %d)\n", COM1_ADDR, COM1_IRQ);
    }

    const char *dongle_name = PHOTOPLAY_DONGLE;

    lpt_ports[0].enabled = 1;
    lpt_ports[0].device  = char_get_from_internal_name(dongle_name, DEVICE_LPT);
    if (!lpt_ports[0].device)
        fatal("PeepeeBox: the %s device is missing from this build\n", dongle_name);
    pp_profile_log("PP: LPT1 token: %s\n", dongle_name);
    for (int i = 1; i < PARALLEL_MAX; i++) {
        lpt_ports[i].enabled = 0;
        lpt_ports[i].device  = 0;
    }
}

/* ------------------------------------------------------------------------------------
 * Photo Play 2.0: Microcosm CopyControl.
 *
 * 2.0 carries no dongle.  Its games are wrapped in CopyControl v1.66, whose key is not in
 * any file -- it is the *physical layout* of the disk.  PP2000.CCC's last cluster has to
 * end with a run of a particular byte written past the end of the file, and both
 * CCONTROL.SYS and PP2000.CCC have to start at the exact clusters CCMOVE recorded.
 * Copying an image file by file destroys all of that, which is why every 2.0 image found
 * so far stops with "Run CCMOVE to create a working copy" the moment a game is started.
 * docs/research/24 has the whole mechanism, and the licence cipher.
 *
 * Repairing an image is `tools/ppfix`'s job, not the emulator's: it rewrites directory
 * entries, FAT entries and slack, which is not something to do quietly behind the user's
 * back at every boot.  ppfix stamps LBA 1 -- a sector in the MBR track that no filesystem
 * uses -- when it is done.  All that is left here is to notice a 2.0 image that has not
 * been through it and say so, rather than letting the games fail mysteriously.
 */

#define PP_CC_MARKER "PPBOXCC1"

typedef struct {
    FILE    *f;
    uint32_t part;
    uint32_t bps;
    uint32_t spc;
    uint32_t fat_lba;
    uint32_t root_lba;
    uint32_t root_secs;
    uint32_t data_lba;
    uint32_t nfat;
    uint32_t spf;
    uint8_t *fat;
} pp_fat_t;

static uint16_t
pp_rd16(const uint8_t *p)
{
    return (uint16_t) (p[0] | (p[1] << 8));
}

static uint32_t
pp_rd32(const uint8_t *p)
{
    return (uint32_t) (p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24));
}

static int
pp_sec_read(pp_fat_t *v, uint32_t lba, uint32_t count, uint8_t *buf)
{
    if (fseeko64(v->f, (uint64_t) lba * v->bps, SEEK_SET) != 0)
        return 0;
    return fread(buf, v->bps, count, v->f) == count;
}

static uint16_t
pp_fat_get(const pp_fat_t *v, uint16_t cl)
{
    return pp_rd16(&v->fat[cl * 2]);
}

static uint32_t
pp_clus_lba(const pp_fat_t *v, uint16_t cl)
{
    return v->data_lba + ((uint32_t) (cl - 2) * v->spc);
}

static int
pp_fat_open(pp_fat_t *v, const char *fn)
{
    uint8_t sec[512];

    memset(v, 0, sizeof(pp_fat_t));
    v->bps = 512;
    v->f   = plat_fopen64((char *) fn, "rb");
    if (v->f == NULL)
        return 0;
    if (!pp_sec_read(v, 0, 1, sec) || (pp_rd16(&sec[510]) != 0xAA55))
        return 0;
    v->part = pp_rd32(&sec[0x1BE + 8]);
    if ((v->part == 0) || (v->part > (1U << 24)))
        return 0;
    if (!pp_sec_read(v, v->part, 1, sec))
        return 0;
    v->bps  = pp_rd16(&sec[0x0B]);
    v->spc  = sec[0x0D];
    v->nfat = sec[0x10];
    v->spf  = pp_rd16(&sec[0x16]);
    if ((v->bps != 512) || (v->spc == 0) || (v->nfat == 0) || (v->spf == 0))
        return 0;
    v->fat_lba   = v->part + pp_rd16(&sec[0x0E]);
    v->root_lba  = v->fat_lba + (v->nfat * v->spf);
    v->root_secs = ((uint32_t) pp_rd16(&sec[0x11]) * 32) / v->bps;
    v->data_lba  = v->root_lba + v->root_secs;
    v->fat       = (uint8_t *) malloc(v->spf * v->bps);
    if (v->fat == NULL)
        return 0;
    return pp_sec_read(v, v->fat_lba, v->spf, v->fat);
}

static void
pp_fat_close(pp_fat_t *v)
{
    if (v->fat != NULL)
        free(v->fat);
    if (v->f != NULL)
        fclose(v->f);
    v->fat = NULL;
    v->f   = NULL;
}

/* Find an 11-byte "NAME    EXT" entry.  dir_cl 0 means the root directory. */
static int
pp_dir_find(pp_fat_t *v, uint16_t dir_cl, const char *name11, uint16_t *cl_out,
            uint32_t *size_out)
{
    uint8_t *buf = (uint8_t *) malloc(v->spc * v->bps);
    int      hit = 0;

    if (buf == NULL)
        return 0;
    for (int guard = 0; (guard < 64) && !hit; guard++) {
        const uint32_t lba  = dir_cl ? pp_clus_lba(v, dir_cl) : v->root_lba;
        const uint32_t secs = dir_cl ? v->spc : v->root_secs;

        if (!pp_sec_read(v, lba, secs, buf))
            break;
        for (uint32_t i = 0; i < ((secs * v->bps) / 32); i++) {
            const uint8_t *e = &buf[i * 32];

            if ((e[0] == 0x00) || (e[0] == 0xE5))
                continue;
            if (!memcmp(e, name11, 11)) {
                if (cl_out != NULL)
                    *cl_out = pp_rd16(&e[0x1A]);
                if (size_out != NULL)
                    *size_out = pp_rd32(&e[0x1C]);
                hit = 1;
                break;
            }
        }
        if (!dir_cl)
            break;
        dir_cl = pp_fat_get(v, dir_cl);
        if ((dir_cl < 2) || (dir_cl >= 0xFFF0))
            break;
    }
    free(buf);
    return hit;
}

/* The NSB number -- the build the cabinet shipped as, and the thing the folders these
   images arrive in are named after.  Every dongle-era release keeps it in MENU\NSB.NR;
   Photo Play 2.0 has no MENU directory and keeps it in MAIN\KEY.DAT instead.  It is plain
   text and not always digits: "A3735", "IGO7 MK002", "C519A SP1", "8778".  Some images
   carry the file but leave it zeroed, which counts as not having one. */
static int
pp_read_small(pp_fat_t *v, uint16_t dir_cl, const char *name11, char *out, size_t sz)
{
    uint16_t cl   = 0;
    uint32_t size = 0;
    uint8_t *buf;
    size_t   n;

    if (!pp_dir_find(v, dir_cl, name11, &cl, &size) || (cl < 2) || (size == 0))
        return 0;

    buf = (uint8_t *) malloc(v->spc * v->bps);
    if (buf == NULL)
        return 0;
    if (!pp_sec_read(v, pp_clus_lba(v, cl), v->spc, buf)) {
        free(buf);
        return 0;
    }

    n = (size < (sz - 1)) ? size : (sz - 1);
    memcpy(out, buf, n);
    out[n] = '\0';
    free(buf);

    /* Trim the line ending and any padding, and reject a zeroed file. */
    for (size_t i = 0; i < n; i++)
        if ((out[i] == '\r') || (out[i] == '\n') || (out[i] == '\032')) {
            out[i] = '\0';
            break;
        }
    for (size_t i = strlen(out); i && ((out[i - 1] == ' ') || (out[i - 1] == '\0')); i--)
        out[i - 1] = '\0';
    return out[0] != '\0';
}

/* The NSB number an image carries, for anything that wants it on its own --
   the hard disk image manager lists it, because it is what tells two images of
   the same release and territory apart. */
int
photoplay_image_nsb(const char *fn, char *out, size_t sz)
{
    pp_fat_t v;
    uint16_t dir = 0;

    if ((out == NULL) || (sz == 0))
        return 0;

    out[0] = '\0';

    if (!pp_fat_open(&v, fn)) {
        pp_fat_close(&v);
        return 0;
    }

    if (pp_dir_find(&v, 0, "MENU       ", &dir, NULL))
        pp_read_small(&v, dir, "NSB     NR ", out, sz);
    if ((out[0] == '\0') && pp_dir_find(&v, 0, "MAIN       ", &dir, NULL))
        pp_read_small(&v, dir, "KEY     DAT", out, sz);

    pp_fat_close(&v);

    return out[0] != '\0';
}

/* What to call this image in the window title: the release it says it is, plus its NSB
   number.  Photo Play 2.0 does not carry a MAIN.SET to name itself, so it is identified
   from its VERSION.STR and its menu instead -- which also tells 2.01 from 2.0.

   Public because the hard disk image manager has to name the machine the moment it
   picks an image: pc_reset_hard() only raises a flag, so the reset that would set
   vm_name has not happened yet when the title is redrawn. */
void
photoplay_image_label(const char *fn, char *out, size_t sz)
{
    char nsb[32]  = "";
    char name[64] = "";

    out[0] = '\0';

    photoplay_image_nsb(fn, nsb, sizeof(nsb));

    if (!photoplay_identify(fn, name, sizeof(name)) &&
        !photoplay_identify_pp20(fn, name, sizeof(name), NULL, 0, NULL, 0))
        name[0] = '\0';

    if (name[0] && nsb[0])
        snprintf(out, sz, "%s - NSB: %s", name, nsb);
    else if (name[0])
        snprintf(out, sz, "%s", name);
    else if (nsb[0])
        snprintf(out, sz, "NSB: %s", nsb);
}

/* Warn about a Photo Play 2.0 image that ppfix has not repaired.  Read-only: this looks
   and tells, it does not touch the image. */
static void
pp_check_copycontrol(const char *fn)
{
    static int told = 0;
    pp_fat_t   v;
    uint16_t dir_exe = 0;
    uint16_t dir_cc  = 0;
    uint8_t  sec[512];

    if (!pp_fat_open(&v, fn)) {
        pp_fat_close(&v);
        return;
    }
    if (!pp_dir_find(&v, 0, "EXE        ", &dir_exe, NULL) ||
        !pp_dir_find(&v, dir_exe, "PP2000  081", &dir_cc, NULL) ||
        !pp_dir_find(&v, dir_cc, "CCONTROLSYS", NULL, NULL) ||
        !pp_dir_find(&v, dir_cc, "PP2000  CCC", NULL, NULL)) {
        pp_fat_close(&v);
        return; /* not a 2.0 image */
    }

    if (pp_sec_read(&v, 1, 1, sec) && !memcmp(sec, PP_CC_MARKER, 8)) {
        pp_profile_log("PP: Photo Play 2.0 image, CopyControl layout repaired"
                       " (CCONTROL.SYS at %u, PP2000.CCC at %u, slack %02X)\n",
                       pp_rd16(&sec[8]), pp_rd16(&sec[10]), sec[12]);
        pp_fat_close(&v);
        return;
    }
    pp_fat_close(&v);

    pp_profile_log("PP: Photo Play 2.0 image has not been repaired -- games will refuse"
                   " to start\n");

    /* The profile is applied more than once during start-up; say this once. */
    if (told)
        return;
    told = 1;
    ui_msgbox_header(MBX_WARNING, (char *) "Photo Play 2.0 image needs repairing",
                     (char *) "This is a Photo Play 2.0 image, and its Microcosm "
                              "CopyControl layout has not been restored.\n\n"
                              "The machine will boot and the menu will work, but the "
                              "games will fail to start and drop straight back to "
                              "the menu.\n\n"
                              "The protection keys on where two files physically sit on "
                              "the disk and on a pattern hidden past the end of one of "
                              "them -- none of which survives copying an image file by "
                              "file.\n\n"
                              "Run ppfix.exe -- it sits next to PeepeeBox.exe -- on "
                              "the image once to put the layout back. "
                              "It changes no game file.");
}

/* Which image this run boots: the one the hard disk image manager was pointed
   at, or the HardDisk.img next to the executable.  Everything that needs to
   know -- what to mount, and what to tell the dongle the disk is -- has to
   agree, so they all come through here. */
static void
pp_disk_path(char *out, size_t outsz)
{
    const char *picked = photoplay_selected_image();

    if (hdd_manager && (picked[0] != '\0')) {
        snprintf(out, outsz, "%s", picked);
        return;
    }

    path_append_filename(out, exe_path, PHOTOPLAY_DISK_IMAGE);
}

/* Mount the disk as the single IDE master, with the geometry implied by its
   size.  That is HardDisk.img from the emulator's own directory, unless the
   hard disk image manager is switched on and has been pointed at one out of
   the library for this run.

   This runs again from pc_reset_hard_init(), which is what makes picking an
   image in the manager take effect on a hard reset rather than at the next
   launch. */
static void
pp_apply_disk(void)
{
    char     fn[MAX_IMAGE_PATH_LEN];
    FILE    *fp;
    uint64_t bytes   = 0;
    uint32_t sectors;

    for (int i = 0; i < HDD_NUM; i++)
        memset(&hdd[i], 0, sizeof(hard_disk_t));

    pp_disk_path(fn, sizeof(fn));

    fp = plat_fopen64(fn, "rb");
    if (fp == NULL) {
        /* Deliberately do not fall through to 86Box's create-on-open path: it
           would silently produce a blank multi-gigabyte image and boot to a
           dead machine, which looks like a corrupt disk rather than a missing
           one.  Leave the disk disabled and say so. */
        pp_profile_log("PP: %s not found -- no disk attached\n", fn);
        return;
    }
    if (!fseeko64(fp, 0, SEEK_END))
        bytes = (uint64_t) ftello64(fp);
    fclose(fp);

    sectors = (uint32_t) (bytes >> 9);
    if (sectors < (PP_SPT * PP_HPC)) {
        pp_profile_log("PP: %s is too small to be a disk image (%llu bytes)\n",
                       fn, (unsigned long long) bytes);
        return;
    }

    hdd[0].bus_type     = HDD_BUS_IDE;
    hdd[0].ide_channel  = 0; /* primary master */
    hdd[0].spt          = PP_SPT;
    hdd[0].hpc          = PP_HPC;
    hdd[0].tracks       = sectors / (PP_SPT * PP_HPC);
    hdd[0].wp           = 0;
    hdd[0].speed_preset = hdd_preset_get_from_internal_name("ramdisk");
    strcpy(hdd[0].fn, fn);

    pp_profile_log("PP: disk %s, %u/%u/%u\n", fn, hdd[0].tracks, hdd[0].hpc, hdd[0].spt);

    /* 2.0 images arrive with their CopyControl layout destroyed by imaging; put it
       back before the machine starts.  No other release is touched by this. */
    pp_check_copycontrol(fn);

    /* Name the window after what the image actually is, rather than after
       whatever the working directory happens to be called -- with -P . that
       came out as ".".  The image says so itself in \FOTO\SETTINGS\MAIN.SET. */
    char ident[96];

    photoplay_image_label(fn, ident, sizeof(ident));
    if (ident[0]) {
        strncpy(vm_name, ident, sizeof(vm_name) - 1);
        vm_name[sizeof(vm_name) - 1] = '\0';
        pp_profile_log("PP: image identified as %s\n", ident);
    }
}

/* What the disk image says it is, cached.  The dongle asks again on every hard
   reset, and the answer cannot change without restarting the emulator, so the
   FAT is walked once. */
static int  pp_ident_done = 0;
static int  pp_ident_ok   = 0;
static int  pp_ident_pp20 = 0;
static char pp_ident_banner[64];
static char pp_ident_terr[16];

int
photoplay_image_ident(char *banner_out, size_t bsz, char *terr_out, size_t tsz)
{
    if (!pp_ident_done) {
        char fn[MAX_IMAGE_PATH_LEN];
        char disp[64];

        pp_ident_done = 1;
        pp_disk_path(fn, sizeof(fn));
        pp_ident_ok   = photoplay_identify_ex(fn, disp, sizeof(disp),
                                              pp_ident_banner, sizeof(pp_ident_banner),
                                              pp_ident_terr, sizeof(pp_ident_terr));

        /* 2.0 has no MAIN.SET, so it lands here as not identified -- which is the
           right answer for the dongle, and is left that way.  Whether it was 2.0 is
           kept as a separate answer, for photoplay_image_is_pp20(). */
        pp_ident_pp20 = !pp_ident_ok &&
                        photoplay_identify_pp20(fn, disp, sizeof(disp), NULL, 0, NULL, 0);
    }

    if (banner_out != NULL)
        snprintf(banner_out, bsz, "%s", pp_ident_banner);
    if (terr_out != NULL)
        snprintf(terr_out, tsz, "%s", pp_ident_terr);

    return pp_ident_ok && (pp_ident_banner[0] != 0);
}

/* A file out of the disk image this run boots -- see photoplay_read_file(). */
uint8_t *
photoplay_image_read_file(const char *const *path83, int depth, uint32_t *size_out,
                          uint32_t cap)
{
    char fn[MAX_IMAGE_PATH_LEN];

    pp_disk_path(fn, sizeof(fn));
    return photoplay_read_file(fn, path83, depth, size_out, cap);
}

/* Whether the image this run boots is Photo Play 2.0.  Not part of
   photoplay_image_ident()'s answer on purpose: the dongle's banner is built from that,
   and 2.0 has no dongle to describe.  This is for decisions that only need to know the
   image was read and which generation it is -- whether the 2008 reader may take COM2
   away from the Dataprint, for one.  Same cache, same invalidation. */
int
photoplay_image_is_pp20(void)
{
    photoplay_image_ident(NULL, 0, NULL, 0);

    return pp_ident_pp20;
}

/* The optional CD-ROM drive.

   The cabinets shipped without one -- everything ran from the hard disk -- but
   installation and service media exist, so it is worth being able to attach a
   drive.  What it is not worth is making it configurable: there is exactly one
   sensible answer, a generic 52x ATAPI drive as secondary master, which leaves
   the primary channel to HardDisk.img and is fast enough that nothing waits on
   it.  So the only choice is whether it is there at all. */
int
photoplay_cdrom_enabled(void)
{
    return !!config_get_int(PHOTOPLAY_SECTION, "cdrom", 0);
}

void
photoplay_set_cdrom_enabled(int enabled)
{
    config_set_int(PHOTOPLAY_SECTION, "cdrom", !!enabled);
}

/* Which IRQ the touchscreen's COM3 is wired to: the PC standard 4, which is what the
   cabinets used.

   Getting this wrong fails in the most misleading way available.  A touchscreen driver
   *polls* the port while it interrogates and configures the controller, so detection
   succeeds on either IRQ and the cabinet cheerfully reports the part as found.  It then
   installs its own ISR and never polls again, so the first touch packet puts one byte in
   the receive register, nothing services the interrupt, Data Ready stays set, and the
   part stalls with the rest of the packet still queued.  Touch is dead and nothing says
   so.  A rig that moved the interrupt moves it in the touchscreen's own options. */
int
photoplay_com3_irq(void)
{
    /* It stops being a constant the moment fun.link is fitted.  funworld's link
       driver takes the vector for its own IRQ -- 4, from their port table -- and
       throws the old one away rather than chaining to it, so whatever else was on
       IRQ 4 stops being serviced.  In this machine that is the touchscreen, and
       the symptom is touch dying silently the moment the menu opens the bus.

       The cabinets clearly did not all run COM3 on 4: the calibration paths in
       AUTOPTS.BAT are `monitor /c3 /i12`, `/i10`, `/i4` and `/i3`, so funworld
       shipped it on any of four interrupts and an operator with an adapter fitted
       would have moved it.  So it can be moved -- in the touchscreen's own
       Options, whose IRQ overrides this -- and this is the automatic value, what
       the port comes up on when that says Automatic.

       Which one it moves to is not a guess.  funworld's service manual lists the
       cabinet's four serial ports as

           COM A  3F8 / IRQ4   25-pin   fun.link
           COM B  2F8 / IRQ3    9-pin   Data Print
           COM C  3E8 / IRQ3    9-pin   SMT3 serial touchscreen controller
           COM D  2E8 / IRQ10   9-pin   modem

       and the fault-finding page for "screen OK, touchscreen does not work" says
       to check the jumpers on the controller: `Address: A1, A4, A5` and
       `Interrupt: I4 / fun.link I3`.  So a cabinet with an adapter fitted has its
       touchscreen jumpered to 3, and that is what automatic does here.  IRQ 3 is
       free on these machines -- it was only taken when an ISA MicroTouch bus card
       stood in for the SMT3 serial controller.

       An explicit IRQ in the touchscreen's Options still wins over this, because
       the guest has to agree: its own driver installs on whatever interrupt it
       believes COM3 is on, and if that turns out to be fixed, that is the knob
       that says so. */
    return photoplay_funlink_enabled() ? 3 : COM3_IRQ;
}

/* The optional modem on COM4, by device internal name; "" when none is fitted.

   The cabinets that were on fun.net had an external modem hanging off COM4, and
   the modem database on the disk itself -- \FN_SYS\DATABASE\NETWORK\MD_NAME.CSV
   -- names the two these machines are found with: an ELSA MicroLink 56k and a
   Diamond SupraExpress 56e PRO.  Plenty of cabinets never had either and every
   game runs without one, so this is a part that is fitted rather than a part
   that is.  A name, not an index, because indices move when the device table
   does.  Persisted in [Photo Play]; chosen from the toolbar. */
const char *
photoplay_modem(void)
{
    static char name[64];
    const char *s = config_get_string(PHOTOPLAY_SECTION, "modem", "");

    /* A name this build does not have reads as "no modem" rather than being
       fatal.  An ini file is easy to mistype, and a cabinet with no modem is
       what most of them were -- so that is the safe way to be wrong. */
    if ((s == NULL) || !char_get_from_internal_name(s, DEVICE_COM))
        return "";
    snprintf(name, sizeof(name), "%s", s);
    return name;
}

/* The image the hard disk image manager picked, for this run only.

   Nothing writes this to a config file on purpose.  A rig folder is a
   complete cabinet -- its own image, its own nvr -- and the manager is a way
   to run something else for a while, not a way to re-point that folder
   permanently.  So the pick survives hard resets, because pp_apply_disk()
   runs again on each one and has to keep the image the user chose, and dies
   with the process. */
static char pp_image[1024] = { '\0' };

const char *
photoplay_selected_image(void)
{
    return pp_image;
}

void
photoplay_set_selected_image(const char *path)
{
    /* The dongle answers out of a cache of what the disk says it is, keyed on
       nothing -- it was only ever asked about one image.  Changing the disk
       under it has to throw that away, or the token keeps answering for the
       previous image and every check fails. */
    pp_ident_done = 0;
    pp_ident_ok   = 0;
    pp_ident_pp20 = 0;
    pp_ident_banner[0] = '\0';
    pp_ident_terr[0]   = '\0';

    if ((path == NULL) || (path[0] == '\0')) {
        pp_image[0] = '\0';
        return;
    }

    snprintf(pp_image, sizeof(pp_image), "%s", path);
}

void
photoplay_set_modem(const char *internal_name)
{
    config_set_string(PHOTOPLAY_SECTION, "modem",
                      (char *) ((internal_name != NULL) ? internal_name : ""));
}

/* The parts to offer, in the order MD_NAME.CSV lists them.  Two of the thirty
   modems in funworld's table are the ones these cabinets are actually found
   with; the rest are ISDN terminal adapters, GSM modules and parts for other
   funworld machines.  Adding a third is a line here and a row in the model table
   in char_modem.c. */
const char *
photoplay_modem_list(int index)
{
    static const char *const modems[] = {
        PHOTOPLAY_MODEM_ELSA,
        PHOTOPLAY_MODEM_SUPRA,
        NULL
    };

    if ((index < 0) || (index >= (int) ((sizeof(modems) / sizeof(modems[0])) - 1)))
        return NULL;
    return modems[index];
}

/* The machine licence, "machlic".  FN_SYS.EXE derives it from the dongle's
   iButton ROM serial -- six bytes, written as twelve hex digits in reverse
   byte order -- and treats a change as a new machine: TECHDATA.TAB and
   COUNTER.TAB are wiped and fun.net addresses the cabinet by it
   (/master/outgoing/machine/<machlic>).  The emulated dongle's serial used to
   be the fixed "PPBOX" (machlic 00584F425050), which made every image on
   every PeepeeBox the same cabinet to a fun.net server.

   [Photo Play] machlic = <12 hex digits>   fixes it, in the cabinet's own notation;
   [Photo Play] machlic = random            draws a new one and writes it back, so
                                            it persists until asked for again;
   absent, or anything else                 the old PPBOX default.
   See docs/research/35-ethernet.md. */
const char *
photoplay_machlic(void)
{
    static char lic[13];
    const char *s = config_get_string(PHOTOPLAY_SECTION, "machlic", "");
    int         ok = (s != NULL) && (strlen(s) == 12);

    for (int i = 0; ok && (i < 12); i++)
        ok = isxdigit((unsigned char) s[i]);
    if (ok) {
        for (int i = 0; i < 12; i++)
            lic[i] = toupper((unsigned char) s[i]);
        lic[12] = '\0';
        return lic;
    }
    /* "random" and "pool:N" draw from the pool shared with the fun.net stand-in
       (machlic_pool.py there): the server registers every entry in advance, so
       a cabinet with a pooled licence passes the operator-password check and
       gets a machine script without anyone having heard of it first. */
    int idx = -1;
    if ((s != NULL) && !stricmp(s, "random")) {
        srand((unsigned) time(NULL) ^ (unsigned) plat_get_ticks());
        idx = rand() % PHOTOPLAY_MACHLIC_POOL;
    } else if ((s != NULL) && !strnicmp(s, "pool:", 5) && (atoi(s + 5) >= 0) && (atoi(s + 5) < PHOTOPLAY_MACHLIC_POOL))
        idx = atoi(s + 5);
    if (idx >= 0) {
        photoplay_machlic_pool(idx, lic);
        config_set_string(PHOTOPLAY_SECTION, "machlic", lic);
        pp_profile_log("PP: machlic %s from the pool (entry %d)\n", lic, idx);
        return lic;
    }
    return "00584F425050";
}

/* Pool entry i: the first six bytes of SHA3-256("PeepeeBox machlic i"), as
   twelve upper-case hex digits.  machlic_pool.py must agree, byte for byte. */
void
photoplay_machlic_pool(int i, char lic[13])
{
    SHA3Context cx;
    char        seed[40];

    snprintf(seed, sizeof(seed), "PeepeeBox machlic %d", i);
    SHA3Init(&cx, 256);
    SHA3Update(&cx, (const unsigned char *) seed, strlen(seed));
    const unsigned char *h = SHA3Final(&cx);
    for (int k = 0; k < 6; k++)
        snprintf(lic + 2 * k, 3, "%02X", h[k]);
    lic[12] = '\0';
}

/* Which pool entry a machlic is, or -1 when it is not from the pool. */
int
photoplay_machlic_pool_index(const char *lic)
{
    char entry[13];

    if ((lic == NULL) || (strlen(lic) != 12))
        return -1;
    for (int i = 0; i < PHOTOPLAY_MACHLIC_POOL; i++) {
        photoplay_machlic_pool(i, entry);
        if (!stricmp(entry, lic))
            return i;
    }
    return -1;
}

/* Set the machine licence: twelve hex digits, "random" or "pool:N", as the
   config key takes them.  Read back through photoplay_machlic(). */
void
photoplay_set_machlic(const char *lic)
{
    config_set_string(PHOTOPLAY_SECTION, "machlic", (char *) lic);
}

/* The six ROM serial bytes the dongle presents for the machlic above. */
void
photoplay_machlic_serial(uint8_t serial[6])
{
    const char *lic = photoplay_machlic();
    for (int i = 0; i < 6; i++) {
        unsigned v;
        sscanf(lic + 2 * (5 - i), "%2x", &v);
        serial[i] = (uint8_t) v;
    }
}

/* Which IRQ COM4 is wired to: 10, not the PC-standard 3.

   This is not a preference either.  An IGO 6 image still carries the NET.CFG its
   last dial session wrote, and it says `PORT 02E8` / `INT 10`.  The ODI PPP
   driver takes both from that file, installs an ISR on the interrupt it names
   and then stops polling -- so a modem on IRQ 3 answers the AT interrogation
   perfectly, the cabinet reports the part as found, and the link dies the moment
   PPP starts.  The same failure shape as the touchscreen's COM3; see
   photoplay_com3_irq(). */
int
photoplay_com4_irq(void)
{
    return PHOTOPLAY_MODEM_IRQ;
}

/* Whether the modem's speaker is heard (Tools > Sound > Modem sounds).

   The cabinets tell their modem ATM1L3 -- speaker on, loud, until the carrier
   -- so a real one announced every nightly call.  This only decides whether
   you hear it: the call takes as long as a real modem's either way.  Read on
   the sound thread, so it is kept in a plain int rather than looked up in the
   config there. */
static volatile int modem_sounds = -1;

int
photoplay_modem_sounds(void)
{
    if (modem_sounds < 0)
        modem_sounds = !!config_get_int(PHOTOPLAY_SECTION, "modem_sounds", 1);
    return modem_sounds;
}

void
photoplay_set_modem_sounds(int on)
{
    modem_sounds = !!on;
    config_set_int(PHOTOPLAY_SECTION, "modem_sounds", modem_sounds);
}

/* Whether the fun.link adapter is fitted to COM1.

   fun.link is the box that joins cabinets into one bus so their games can play
   each other -- funworld's own advert for it draws four machines in a ring.  It
   is a serial bus, not the parallel link its 25-pin plug suggests: the games
   themselves say "LINK ERROR: No serial-port found !!!!. Please check mainboard
   COM-settings", and every build that has the driver opens COM1 at 115200 8N1.

   Two things make this a fitted part rather than a fixed one.  Most cabinets
   never had an adapter, and -- more to the point -- most disk images cannot use
   one.  Only 1998/99, 2000 and 2001 can start a linked game: I.G.O. 1 and 2 still
   carry the serial driver, but their menu launches every game with /IPX=0 and so
   never enters link mode, and from I.G.O. 3 the driver is gone too.
   docs/research/34-funlink.md has the per-generation table.

   Everything past "is it there" is the device's own: who hosts the bus, where it
   is, and which port.  Persisted in [Photo Play]. */
int
photoplay_funlink_enabled(void)
{
    return !!config_get_int(PHOTOPLAY_SECTION, "funlink", 0);
}

void
photoplay_set_funlink_enabled(int enabled)
{
    config_set_int(PHOTOPLAY_SECTION, "funlink", !!enabled);
}

/* Which touchscreen is attached.

   The cabinets shipped a 3M MicroTouch on COM3, and that is still the default and
   still what every disk image expects.  Elo SmartSet parts turn up in the same
   machines though, and a cabinet with one fitted needs the emulator to speak Elo
   instead -- so this is a setting rather than a constant.  It is a device internal
   name, not an index, because indices move when the device table does.

   A name this build does not have is ignored rather than fatal: an ini file is
   easy to mistype, and dropping back to the MicroTouch always boots. */
const char *
photoplay_touchscreen(void)
{
    static char name[64];
    const char *dflt = PHOTOPLAY_TABLET;

    /* The cabinets shipped MicroTouch and every I.G.O. release expects one, so that is
       the default.  A choice already in the ini still wins: this only supplies it. */
    const char *s = config_get_string(PHOTOPLAY_SECTION, "touchscreen", (char *) dflt);

    if ((s == NULL) || !tablet_get_from_internal_name((char *) s))
        return dflt;
    snprintf(name, sizeof(name), "%s", s);
    return name;
}

void
photoplay_set_touchscreen(const char *internal_name)
{
    config_set_string(PHOTOPLAY_SECTION, "touchscreen", (char *) internal_name);
}

/* The receipt-printer protocol is common to both mechanisms, so changing this
   setting is a presentation/mechanics change and does not restart the guest.
   Unknown hand-edited values fall back to the established DPU-414. */
const char *
photoplay_printer(void)
{
    const char *s = config_get_string(PHOTOPLAY_SECTION, "printer",
                                      PHOTOPLAY_PRINTER_DPU414);

    if ((s != NULL) && !strcmp(s, PHOTOPLAY_PRINTER_DP3000))
        return PHOTOPLAY_PRINTER_DP3000;
    return PHOTOPLAY_PRINTER_DPU414;
}

void
photoplay_set_printer(const char *internal_name)
{
    const char *value = ((internal_name != NULL)
                         && !strcmp(internal_name, PHOTOPLAY_PRINTER_DP3000))
                      ? PHOTOPLAY_PRINTER_DP3000
                      : PHOTOPLAY_PRINTER_DPU414;

    config_set_string(PHOTOPLAY_SECTION, "printer", (char *) value);
}

int
photoplay_dataprint_english(void)
{
    return !!config_get_int(PHOTOPLAY_SECTION, "dataprint_english", 0);
}

void
photoplay_set_dataprint_english(int enabled)
{
    config_set_int(PHOTOPLAY_SECTION, "dataprint_english", !!enabled);
}

/* The optional 3.5" floppy drive.

   Like the CD-ROM, the cabinets did not have one and the software never asks
   for one, but service and installation media exist on 1.44M disks.  The drive
   is a 3.5" 1.44M as drive A: -- the only kind worth having here -- so again
   the only choice is whether it is attached. */
int
photoplay_fdd_enabled(void)
{
    return !!config_get_int(PHOTOPLAY_SECTION, "floppy", 0);
}

void
photoplay_set_fdd_enabled(int enabled)
{
    config_set_int(PHOTOPLAY_SECTION, "floppy", !!enabled);
}

/* The network card.  No cabinet left the factory with one, but a Photo Play
   whose FN_SYS.EXE carries the Ethernet option (CONNTYPE=ETHERNET) transmits
   through a Realtek RTL8139 packet driver instead of the modem.  So it is a part
   that can be fitted, like the drives, and it is off until it has been: the
   cabinets never had one.  Fitted, it is the first card and always the
   RTL8139C+.  It is switched on by choosing that card as NIC 1 in the Network
   settings, which then sets this.

   A key of its own, rather than whatever card [Network] names, because from 1.9
   to 1.10 the card was fitted unconditionally and every config saved in that
   time names it there -- reading that as a choice would leave it on everywhere.

   What the card is plugged into -- the local switch on this host or a remote
   switch on the internet, with or without a secret -- stays the user's choice in
   the Network settings and persists in [Network] as usual, card or no card, so
   switching it off and on again keeps it; an unset type becomes the local switch.
   See docs/research/35-ethernet.md. */
int
photoplay_net_enabled(void)
{
    return !!config_get_int(PHOTOPLAY_SECTION, "network", 0);
}

void
photoplay_set_net_enabled(int enabled)
{
    config_set_int(PHOTOPLAY_SECTION, "network", !!enabled);
}

static void
pp_apply_network(void)
{
    const int enabled = photoplay_net_enabled();

    net_cards_conf[0].device_num = enabled ? network_card_get_from_internal_name(PHOTOPLAY_NIC) : 0;
    if (enabled && (net_cards_conf[0].device_num <= 0))
        fatal("PeepeeBox: the %s network card is missing from this build\n", PHOTOPLAY_NIC);
    if (net_cards_conf[0].net_type == NET_TYPE_NONE)
        net_cards_conf[0].net_type = NET_TYPE_NLSWITCH;
    for (int i = 1; i < NET_CARD_MAX; i++) {
        net_cards_conf[i].device_num = 0;
        net_cards_conf[i].net_type   = NET_TYPE_NONE;
    }
    if (!enabled) {
        pp_profile_log("PP: network: no card fitted\n");
        return;
    }
    pp_profile_log("PP: network: %s on %s%s%s (type %d, host \"%s\")\n", PHOTOPLAY_NIC,
                   (net_cards_conf[0].net_type == NET_TYPE_NRSWITCH) ? "remote switch " : "the local switch",
                   (net_cards_conf[0].net_type == NET_TYPE_NRSWITCH) ? net_cards_conf[0].nrs_hostname : "",
                   net_cards_conf[0].secret[0] ? " (secret)" : "",
                   net_cards_conf[0].net_type, net_cards_conf[0].nrs_hostname);
}

static void
pp_apply_floppy(void)
{
    const int enabled = photoplay_fdd_enabled();

    for (int i = 0; i < FDD_NUM; i++) {
        fdd_set_type(i, 0);
        fdd_set_turbo(i, 0);
        fdd_set_check_bpb(i, 1);
    }

    if (!enabled)
        return;

    fdd_set_type(0, fdd_get_from_internal_name(PHOTOPLAY_FDD_TYPE));
    pp_profile_log("PP: floppy drive A: attached, 3.5\" 1.44M\n");
}

static void
pp_apply_cdrom(void)
{
    const int enabled = photoplay_cdrom_enabled();

    for (int i = 1; i < CDROM_NUM; i++)
        cdrom[i].bus_type = CDROM_BUS_DISABLED;

    if (!enabled) {
        cdrom[0].bus_type = CDROM_BUS_DISABLED;
        return;
    }

    cdrom[0].bus_type    = CDROM_BUS_ATAPI;
    cdrom[0].ide_channel = PHOTOPLAY_CDROM_CHAN;
    cdrom[0].type        = cdrom_get_from_internal_name(PHOTOPLAY_CDROM_TYPE);
    cdrom[0].speed       = PHOTOPLAY_CDROM_SPEED;
    cdrom[0].cur_speed   = PHOTOPLAY_CDROM_SPEED;
    cdrom[0].sound_on    = 1;

    pp_profile_log("PP: CD-ROM attached, generic %dx ATAPI on secondary master\n",
                   PHOTOPLAY_CDROM_SPEED);
}

void
photoplay_apply_profile(void)
{
    pp_apply_machine();
    pp_apply_video_sound();
    pp_apply_input();
    pp_apply_ports();
    pp_apply_disk();
    pp_apply_cdrom();
    pp_apply_floppy();
    pp_apply_network();

    pp_profile_log("PP: Photo Play profile applied (%s, %s @ %d MHz, %d MB)\n",
                   PHOTOPLAY_MACHINE, PHOTOPLAY_CPU_FAMILY,
                   PHOTOPLAY_CPU_SPEED / 1000000, PHOTOPLAY_MEM_SIZE / 1024);
}
