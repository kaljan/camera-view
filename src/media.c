/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    media.c
 * @brief   The cameras on the CSI connectors and their devices
 *
 * Each receiver of the SoC is a media device with the whole pipeline of its
 * connector: sensor -> cdns_csi2rx -> ticsi2rx -> video nodes. The numbers of
 * all devices change between boots, the address of the receiver does not.
 */
#define _DEFAULT_SOURCE

#include "media.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/media.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define MEDIA_DEVICES   16
#define CAPTURE_SUFFIX  ".ticsi2rx context 0"
#define RECEIVER_SUFFIX ".ticsi2rx"
#define BRIDGE_PREFIX   "cdns_csi2rx."

static const char *const receivers[MEDIA_CONNECTORS] = {
    "platform:30102000.ticsi2rx",
    "platform:30122000.ticsi2rx",
};

static int ends_with(const char *text, const char *suffix)
{
    size_t length = strlen(text);
    size_t size = strlen(suffix);

    return length >= size && strcmp(text + length - size, suffix) == 0;
}

/* The path of a device from its number: sysfs has a link with the name */
static int device_path(const struct media_entity_desc *entity, char path[32])
{
    char link[64];
    char target[256];
    const char *name;
    ssize_t length;

    snprintf(link, sizeof(link), "/sys/dev/char/%u:%u", entity->dev.major,
             entity->dev.minor);
    length = readlink(link, target, sizeof(target) - 1);
    if (length < 0) {
        fprintf(stderr, "%s: %s\n", link, strerror(errno));
        return -1;
    }
    target[length] = '\0';
    name = strrchr(target, '/');
    name = name != NULL ? name + 1 : target;
    if (strlen(name) >= 32 - strlen("/dev/")) {
        fprintf(stderr, "%s: the name is too long\n", target);
        return -1;
    }
    snprintf(path, 32, "/dev/%.26s", name);
    return 0;
}

static int read_pipeline(int fd, struct media_camera *camera)
{
    struct media_entity_desc entity = { .id = MEDIA_ENT_ID_FLAG_NEXT };

    while (ioctl(fd, MEDIA_IOC_ENUM_ENTITIES, &entity) == 0) {
        char *path = NULL;

        if (entity.type == MEDIA_ENT_F_CAM_SENSOR) {
            snprintf(camera->name, sizeof(camera->name), "%s", entity.name);
            path = camera->sensor;
        } else if (entity.type == MEDIA_ENT_F_LENS) {
            path = camera->lens;
        } else if (strncmp(entity.name, BRIDGE_PREFIX,
                           strlen(BRIDGE_PREFIX)) == 0) {
            path = camera->bridge;
        } else if (ends_with(entity.name, RECEIVER_SUFFIX)) {
            path = camera->receiver;
        } else if (ends_with(entity.name, CAPTURE_SUFFIX)) {
            path = camera->capture;
        }
        /* Without a camera the receiver has no nodes, only entities */
        if (path != NULL && entity.dev.major != 0
            && device_path(&entity, path) < 0) {
            return -1;
        }
        entity = (struct media_entity_desc){
            .id = entity.id | MEDIA_ENT_ID_FLAG_NEXT,
        };
    }
    if (errno != EINVAL) {
        fprintf(stderr, "Cannot read the media devices: %s\n",
                strerror(errno));
        return -1;
    }
    if (camera->sensor[0] == '\0' || camera->bridge[0] == '\0'
        || camera->receiver[0] == '\0' || camera->capture[0] == '\0') {
        *camera = (struct media_camera){ 0 };
    }
    return 0;
}

int media_find(struct media_camera cameras[MEDIA_CONNECTORS])
{
    int result = 0;

    memset(cameras, 0, MEDIA_CONNECTORS * sizeof(*cameras));
    for (int i = 0; i < MEDIA_DEVICES && result == 0; i++) {
        struct media_device_info info = { 0 };
        char path[32];
        int fd;

        snprintf(path, sizeof(path), "/dev/media%d", i);
        fd = open(path, O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            if (errno == ENOENT) {
                continue;
            }
            fprintf(stderr, "%s: %s\n", path, strerror(errno));
            return -1;
        }
        if (ioctl(fd, MEDIA_IOC_DEVICE_INFO, &info) == 0) {
            for (int n = 0; n < MEDIA_CONNECTORS && result == 0; n++) {
                if (strcmp(info.bus_info, receivers[n]) == 0) {
                    result = read_pipeline(fd, &cameras[n]);
                }
            }
        }
        close(fd);
    }
    return result;
}
