/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    converter.c
 * @brief   Raw Bayer frames to pictures, by different hardware
 */
#include "converter.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "cpu/cpu.h"
#include "vpac/vpac.h"

static const struct converter_ops *const implementations[] = {
#ifdef WITH_VPAC
    &vpac_converter,
#endif
    &cpu_converter,
};

const struct converter_ops *converter_find(const char *name)
{
    for (size_t i = 0;
         i < sizeof(implementations) / sizeof(implementations[0]); i++) {
        if (strcmp(implementations[i]->name, name) == 0) {
            return implementations[i];
        }
    }
    fprintf(stderr, "This program was built without the conversion '%s'\n",
            name);
    return NULL;
}

struct converter *converter_open(const struct converter_ops *ops,
                                 const struct converter_settings *settings)
{
    return ops->open(settings);
}

void converter_close(struct converter *converter)
{
    if (converter != NULL) {
        converter->ops->close(converter);
    }
}

int converter_process(struct converter *converter, unsigned int raw,
                      unsigned int picture,
                      const struct frame_exposure *exposure,
                      struct converter_result *result)
{
    *result = (struct converter_result){ 0 };
    converter->last = picture;
    return converter->ops->process(converter, raw, picture, exposure, result);
}

void converter_limit(struct converter *converter, const struct area *part)
{
    if (converter->ops->limit != NULL) {
        converter->ops->limit(converter, part);
    }
}

struct mosaic *mosaic_open(const struct converter_ops *ops, int width,
                           int height)
{
    if (ops->mosaic == NULL) {
        fprintf(stderr, "The conversion '%s' cannot put pictures together\n",
                ops->name);
        return NULL;
    }
    return ops->mosaic->open(width, height);
}

void mosaic_close(struct mosaic *mosaic)
{
    if (mosaic != NULL) {
        mosaic->ops->close(mosaic);
    }
}

int mosaic_add(struct mosaic *mosaic, const struct converter *converter,
               const struct area *source, const struct area *target,
               bool above)
{
    return mosaic->ops->add(mosaic, converter, source, target, above);
}

int mosaic_start(struct mosaic *mosaic)
{
    return mosaic->ops->start == NULL ? 0 : mosaic->ops->start(mosaic);
}

int mosaic_compose(struct mosaic *mosaic, unsigned int picture)
{
    return mosaic->ops->compose(mosaic, picture);
}
