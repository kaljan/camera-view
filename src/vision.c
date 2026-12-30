/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    vision.c
 * @brief   The vision_apps library of TI, for the modules that use the ISP
 */
#include "vision.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <linux/dma-buf.h>
#include <sys/ioctl.h>

#include <TI/hwa_kernels.h>
#include <itt_srvr_remote.h>
#include <utils/app_init/include/app_init.h>
#include <utils/mem/include/app_mem.h>

#define CORES_MAX           16

static struct {
    int users;
    bool library_ready;
    bool service_ready;
    bool kernels_loaded;
    vx_context context;
} vision;

int vision_check(vx_status status, const char *what)
{
    if (status == VX_SUCCESS) {
        return 0;
    }
    fprintf(stderr, "ISP: cannot %s: status %d\n", what, (int)status);
    return -1;
}

int vision_check_object(void *object, const char *what)
{
    if (object == NULL) {
        fprintf(stderr, "ISP: cannot create %s\n", what);
        return -1;
    }
    return vision_check(vxGetStatus((vx_reference)object), what);
}

/* An attribute of a processor core, without the end of the line */
static int read_line(int core, const char *attribute, char *text, int size)
{
    char path[64];
    FILE *file;
    char *line;

    snprintf(path, sizeof(path), "/sys/class/remoteproc/remoteproc%d/%s",
             core, attribute);
    file = fopen(path, "r");
    if (file == NULL) {
        return -1;
    }
    line = fgets(text, size, file);
    fclose(file);
    if (line == NULL) {
        return -1;
    }
    text[strcspn(text, "\n")] = '\0';
    return 0;
}

/* Without the firmware the library waits for its answer forever */
static bool is_running(const char *core)
{
    for (int i = 0; i < CORES_MAX; i++) {
        char name[32] = "";
        char state[32] = "";

        if (read_line(i, "name", name, sizeof(name)) == 0
            && strcmp(name, core) == 0
            && read_line(i, "state", state, sizeof(state)) == 0) {
            return strcmp(state, "running") == 0
                   || strcmp(state, "attached") == 0;
        }
    }
    return false;
}

static int check_firmware(void)
{
    static const char *const cores[] = {
        "78400000.r5f", "7e000000.dsp", "7e200000.dsp",
    };

    for (size_t i = 0; i < sizeof(cores) / sizeof(cores[0]); i++) {
        if (!is_running(cores[i])) {
            fprintf(stderr, "ISP: the firmware of the core %s is not"
                    " running\n", cores[i]);
            return -1;
        }
    }
    return 0;
}

static int synchronize(const struct isp_buffer *buffer, uint64_t flags)
{
    struct dma_buf_sync sync = { .flags = flags | DMA_BUF_SYNC_RW };
    int result;

    do {
        result = ioctl(buffer->fd, DMA_BUF_IOCTL_SYNC, &sync);
    } while (result < 0 && (errno == EINTR || errno == EAGAIN));
    if (result < 0) {
        perror("ISP: cannot synchronize a buffer");
    }
    return result;
}

int isp_begin_cpu(const struct isp_buffer *buffer)
{
    return synchronize(buffer, DMA_BUF_SYNC_START);
}

int isp_end_cpu(const struct isp_buffer *buffer)
{
    return synchronize(buffer, DMA_BUF_SYNC_END);
}

int vision_find_descriptor(struct isp_buffer *buffer)
{
    uint32_t offset = 0;

    buffer->fd = (int)appMemGetDmaBufFd(buffer->data, &offset);
    if (buffer->fd < 0 || offset != 0) {
        fprintf(stderr, "ISP: a buffer cannot be shared\n");
        return -1;
    }
    return 0;
}

int vision_make_black(const struct isp_buffer *picture)
{
    size_t uv = picture->uv_offset;

    if (isp_begin_cpu(picture) < 0) {
        return -1;
    }
    memset(picture->data, 0, uv);
    memset((uint8_t *)picture->data + uv, 128, picture->size - uv);
    return isp_end_cpu(picture);
}

static void stop_library(void)
{
    if (vision.kernels_loaded) {
        tivxHwaUnLoadKernels(vision.context);
        vision.kernels_loaded = false;
    }
    if (vision.context != NULL) {
        vxReleaseContext(&vision.context);
    }
    if (vision.service_ready) {
        IttRemoteServer_DeInit();
        vision.service_ready = false;
    }
    if (vision.library_ready) {
        appDeInit();
        vision.library_ready = false;
    }
}

static int start_library(void)
{
    if (check_firmware() < 0
        || vision_check(appInit(), "start the library") < 0) {
        return -1;
    }
    vision.library_ready = true;
    /* It creates the locks that the white balance uses */
    if (vision_check(IttRemoteServer_Init(), "start the tuning service") < 0) {
        return -1;
    }
    vision.service_ready = true;
    vision.context = vxCreateContext();
    if (vision_check_object(vision.context, "the OpenVX context") < 0) {
        return -1;
    }
    tivxHwaLoadKernels(vision.context);
    vision.kernels_loaded = true;
    return 0;
}

vx_context vision_open(void)
{
    if (vision.users == 0 && start_library() < 0) {
        stop_library();
        return NULL;
    }
    vision.users++;
    return vision.context;
}

void vision_close(void)
{
    if (--vision.users == 0) {
        stop_library();
    }
}
