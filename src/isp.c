/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    isp.c
 * @brief   Raw Bayer frames to NV12 with the hardware ISP of the AM67A
 *
 * The ISP (VISS, a part of the VPAC) is driven by the vision_apps firmware
 * on an R5F core. This side builds an OpenVX graph of one node and hands it
 * the frames. They are not copied: the graph gets the address of the buffer
 * that the camera filled, and of the one for the display. The statistics of each frame (H3A) go to the white balance of
 * TI, which runs here on the CPU. Its automatic exposure is off.
 */
#include "isp.h"

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <linux/dma-buf.h>
#include <sys/ioctl.h>

#include <TI/tivx.h>
#include <TI/hwa_kernels.h>
#include <itt_srvr_remote.h>
#include <ti_2a_wrapper.h>
#include <utils/app_init/include/app_init.h>
#include <utils/mem/include/app_mem.h>

#define WB_GAIN_ONE         512
#define PHASE_BGGR          0
#define PHASE_RGGB          3
/*
 * The settings are a row of blocks. A block begins with a header of 32-bit
 * words; the words used here are the kind and the size of the whole block.
 */
#define BLOCK_KIND          4
#define BLOCK_SIZE          76
#define BLOCK_HEADER        80
#define BLOCK_MATRIX        10      /* camera colours to RGB */
#define BLOCK_BALANCE       40
#define BLOCK_SHADING       7       /* of the lens; not in all settings */
#define SHADING_SIZE        168     /* bytes of the table */
#define SHADING_TABLE       172     /* up to the end of the block */
#define MATRIX_SIZE         30      /* 3 lines of 4 numbers, 3 offsets */
#define MATRIX_LINE         8
#define MATRIX_COUNT        4       /* for different light, at the end */
#define BALANCE_POSITIONS   86      /* of blue, red and both greens */
#define ALGORITHM_AUTO      0
#define ALGORITHM_OFF       2
#define MAX_SETTINGS_SIZE   (1024 * 1024)
#define CORES_MAX           16

/* Modes of the algorithms, by channel. The library has no function for them */
extern AlgItt_IssAewb2AControlParams
    aewbCtrlPrms[ISS_SENSORS_MAX_SUPPORTED_SENSOR];

struct isp {
    struct isp_sensor sensor;
    vx_uint32 width;
    vx_uint32 height;
    bool library_ready;
    bool service_ready;
    bool kernels_loaded;
    bool aewb_ready;
    vx_context context;
    vx_graph graph;
    vx_node node;
    /* The graph has one image of each kind; its memory is exchanged */
    tivx_raw_image raw;
    vx_image nv12;
    struct isp_buffer raw_buffers[ISP_RAW_BUFFERS];
    struct isp_buffer pictures[ISP_PICTURES];
    vx_user_data_object config;
    vx_user_data_object viss_settings;
    vx_user_data_object aewb_values;
    vx_user_data_object statistics;
    uint8_t *aewb_settings;         /* the wrapper keeps a pointer to it */
    tivx_aewb_config_t aewb_config;
    TI_2A_wrapper aewb;
    tivx_ae_awb_params_t values;
};

static unsigned int elapsed_us(const struct timespec *start)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (unsigned int)((now.tv_sec - start->tv_sec) * 1000000
                          + (now.tv_nsec - start->tv_nsec) / 1000);
}

static int check(vx_status status, const char *what)
{
    if (status == VX_SUCCESS) {
        return 0;
    }
    fprintf(stderr, "ISP: cannot %s: status %d\n", what, (int)status);
    return -1;
}

static int check_object(void *object, const char *what)
{
    if (object == NULL) {
        fprintf(stderr, "ISP: cannot create %s\n", what);
        return -1;
    }
    return check(vxGetStatus((vx_reference)object), what);
}

/* The caller frees the data */
static uint8_t *read_file(const char *path, size_t *size)
{
    uint8_t *data = NULL;
    FILE *file = fopen(path, "rb");
    long length;

    if (file == NULL) {
        perror(path);
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) == 0 && (length = ftell(file)) > 0
        && length <= MAX_SETTINGS_SIZE && fseek(file, 0, SEEK_SET) == 0) {
        *size = (size_t)length;
        data = malloc(*size);
    }
    if (data != NULL && fread(data, 1, *size, file) != *size) {
        free(data);
        data = NULL;
    }
    fclose(file);
    if (data == NULL) {
        fprintf(stderr, "%s: cannot read the settings\n", path);
    }
    return data;
}

static uint32_t read_word(const uint8_t *data)
{
    uint32_t word;

    memcpy(&word, data, sizeof(word));
    return word;
}

/* NULL if there is no such block, or if the file has another structure */
static uint8_t *find_block(uint8_t *data, size_t size, uint32_t kind,
                           size_t *block_size)
{
    while (size >= BLOCK_HEADER) {
        *block_size = read_word(data + BLOCK_SIZE);
        if (*block_size < BLOCK_HEADER || *block_size > size) {
            return NULL;
        }
        if (read_word(data + BLOCK_KIND) == kind) {
            return data;
        }
        data += *block_size;
        size -= *block_size;
    }
    return NULL;
}

/* Lines of red, green, blue and nothing: exchange the columns */
static int exchange_matrices(uint8_t *data, size_t size)
{
    size_t block_size;
    uint8_t *block = find_block(data, size, BLOCK_MATRIX, &block_size);

    if (block == NULL
        || block_size < BLOCK_HEADER + MATRIX_COUNT * MATRIX_SIZE) {
        return -1;
    }
    block += block_size - MATRIX_COUNT * MATRIX_SIZE;
    for (int i = 0; i < MATRIX_COUNT; i++, block += MATRIX_SIZE) {
        for (int j = 0; j < 3; j++) {
            int16_t line[4];
            int16_t red;

            memcpy(line, block + j * MATRIX_LINE, sizeof(line));
            if (line[3] != 0) {
                return -1;
            }
            red = line[0];
            line[0] = line[2];
            line[2] = red;
            memcpy(block + j * MATRIX_LINE, line, sizeof(line));
        }
    }
    return 0;
}

/*
 * The gains for the 4 pixels of a cell in each node of a grid that fits exactly
 * on the frame. Backwards they are the same for a frame turned by 180 degrees.
 */
static int turn_shading(uint8_t *data, size_t size)
{
    size_t block_size;
    size_t count;
    uint8_t *block = find_block(data, size, BLOCK_SHADING, &block_size);

    if (block == NULL) {
        return 0;
    }
    if (block_size < SHADING_TABLE) {
        return -1;
    }
    count = read_word(block + SHADING_SIZE);
    if (count != block_size - SHADING_TABLE) {
        return -1;
    }
    block += SHADING_TABLE;
    for (size_t i = 0; i < count / 2; i++) {
        uint8_t gain = block[i];

        block[i] = block[count - 1 - i];
        block[count - 1 - i] = gain;
    }
    return 0;
}

/* Where the colours are in a cell of 2x2 pixels */
static int exchange_balance(uint8_t *data, size_t size)
{
    static const uint16_t rggb[4] = { 3, 0, 1, 2 };
    static const uint16_t bggr[4] = { 0, 3, 2, 1 };
    size_t block_size;
    uint8_t *block = find_block(data, size, BLOCK_BALANCE, &block_size);

    if (block == NULL || block_size < BALANCE_POSITIONS + sizeof(rggb)
        || memcmp(block + BALANCE_POSITIONS, rggb, sizeof(rggb)) != 0) {
        return -1;
    }
    memcpy(block + BALANCE_POSITIONS, bggr, sizeof(bggr));
    return 0;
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

static int create_settings(struct isp *isp)
{
    tivx_vpac_viss_params_t params;
    size_t size = 0;
    uint8_t *data;

    tivx_vpac_viss_params_init(&params);
    params.sensor_dcc_id = isp->sensor.dcc_id;
    params.fcp[0].ee_mode = TIVX_VPAC_VISS_EE_MODE_OFF;
    params.fcp[0].mux_output0 = 0;
    params.fcp[0].mux_output1 = 0;
    params.fcp[0].mux_output2 = TIVX_VPAC_VISS_MUX2_NV12;
    params.fcp[0].mux_output3 = 0;
    params.fcp[0].mux_output4 = 3;
    params.fcp[0].chroma_mode = TIVX_VPAC_VISS_CHROMA_MODE_420;
    params.h3a_in = TIVX_VPAC_VISS_H3A_IN_LSC;
    params.h3a_aewb_af_mode = TIVX_VPAC_VISS_H3A_MODE_AEWB;
    params.bypass_glbce = 1;        /* only for sensors with HDR */
    params.bypass_nsf4 = 0;         /* noise filter */
    params.enable_ctx = 1;
    isp->config = vxCreateUserDataObject(isp->context,
                                         "tivx_vpac_viss_params_t",
                                         sizeof(params), &params);
    if (check_object(isp->config, "the parameters of the ISP") < 0) {
        return -1;
    }

    data = read_file(isp->sensor.viss_file, &size);
    if (data == NULL) {
        return -1;
    }
    if (isp->sensor.blue_first
        && (exchange_matrices(data, size) < 0
            || turn_shading(data, size) < 0)) {
        fprintf(stderr, "ISP: %s cannot be used for BGGR\n",
                isp->sensor.viss_file);
        free(data);
        return -1;
    }
    isp->viss_settings = vxCreateUserDataObject(isp->context, "dcc_viss",
                                                size, data);
    free(data);
    return check_object(isp->viss_settings, "the settings of the ISP");
}

static int create_images(struct isp *isp)
{
    tivx_raw_image_create_params_t params = {
        .width = isp->width,
        .height = isp->height,
        .num_exposures = 1,
        .line_interleaved = vx_false_e,
    };

    /* Only the first one is used, but all are checked */
    for (int i = 0; i < TIVX_RAW_IMAGE_MAX_EXPOSURES; i++) {
        params.format[i].pixel_container = TIVX_RAW_IMAGE_16_BIT;
        params.format[i].msb = isp->sensor.bits - 1;
    }
    isp->raw = tivxCreateRawImage(isp->context, &params);
    if (check_object(isp->raw, "the raw image") < 0) {
        return -1;
    }
    isp->nv12 = vxCreateImage(isp->context, isp->width, isp->height,
                              VX_DF_IMAGE_NV12);
    return check_object(isp->nv12, "the output image");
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

static int find_descriptor(struct isp_buffer *buffer)
{
    uint32_t offset = 0;

    buffer->fd = (int)appMemGetDmaBufFd(buffer->data, &offset);
    if (buffer->fd < 0 || offset != 0) {
        fprintf(stderr, "ISP: a buffer cannot be shared\n");
        return -1;
    }
    return 0;
}

/*
 * The first buffer is the one that the library allocated for the image, the
 * others are like it. From now on all of them belong to this program.
 */
static int create_buffers(vx_reference image, struct isp_buffer *buffers,
                          unsigned int count, size_t stride, size_t uv_offset)
{
    void *data = NULL;
    uint32_t size = 0;
    uint32_t entries = 0;

    if (check(tivxReferenceExportHandle(image, &data, &size, 1, &entries),
              "take the memory of an image") < 0) {
        return -1;
    }
    for (unsigned int i = 0; i < count; i++) {
        buffers[i] = (struct isp_buffer){
            .data = i == 0 ? data : tivxMemAlloc(size, TIVX_MEM_EXTERNAL),
            .size = size,
            .fd = -1,
            .stride = stride,
            .uv_offset = uv_offset,
        };
        if (buffers[i].data == NULL) {
            fprintf(stderr, "ISP: no memory for the buffers\n");
            return -1;
        }
        if (find_descriptor(&buffers[i]) < 0) {
            return -1;
        }
    }
    return 0;
}

static void free_buffers(vx_reference image, struct isp_buffer *buffers,
                         unsigned int count)
{
    const void *none = NULL;
    uint32_t size = 0;

    if (buffers[0].data == NULL) {
        return;     /* the memory still belongs to the image */
    }
    tivxReferenceImportHandle(image, &none, &size, 1);
    for (unsigned int i = 0; i < count; i++) {
        if (buffers[i].data != NULL) {
            tivxMemFree(buffers[i].data, (vx_uint32)buffers[i].size,
                        TIVX_MEM_EXTERNAL);
        }
    }
}

static int use_buffer(vx_reference image, const struct isp_buffer *buffer)
{
    const void *data = buffer->data;
    uint32_t size = (uint32_t)buffer->size;

    return check(tivxReferenceImportHandle(image, &data, &size, 1),
                 "give a buffer to an image");
}

/* Mapping an image for the first time also allocates its memory */
static int create_raw_buffers(struct isp *isp)
{
    vx_rectangle_t all = { 0, 0, isp->width, isp->height };
    vx_imagepatch_addressing_t layout;
    vx_map_id map;
    void *data = NULL;

    if (check(tivxMapRawImagePatch(isp->raw, &all, 0, &map, &layout, &data,
                                   VX_WRITE_ONLY, VX_MEMORY_TYPE_HOST,
                                   TIVX_RAW_IMAGE_PIXEL_BUFFER),
              "map the raw image") < 0
        || check(tivxUnmapRawImagePatch(isp->raw, map),
                 "unmap the raw image") < 0) {
        return -1;
    }
    return create_buffers((vx_reference)isp->raw, isp->raw_buffers,
                          ISP_RAW_BUFFERS, (size_t)layout.stride_y, 0);
}

static int create_pictures(struct isp *isp)
{
    vx_rectangle_t all = { 0, 0, isp->width, isp->height };
    vx_imagepatch_addressing_t layout[2];
    uint8_t *planes[2];

    for (vx_uint32 i = 0; i < 2; i++) {
        vx_map_id map;
        void *data = NULL;

        if (check(vxMapImagePatch(isp->nv12, &all, i, &map, &layout[i], &data,
                                  VX_WRITE_ONLY, VX_MEMORY_TYPE_HOST,
                                  VX_NOGAP_X),
                  "map the output image") < 0
            || check(vxUnmapImagePatch(isp->nv12, map),
                     "unmap the output image") < 0) {
            return -1;
        }
        planes[i] = data;
    }
    if (layout[0].stride_y != layout[1].stride_y) {
        fprintf(stderr, "ISP: the planes of a picture differ in stride\n");
        return -1;
    }
    if (create_buffers((vx_reference)isp->nv12, isp->pictures, ISP_PICTURES,
                       (size_t)layout[0].stride_y,
                       (size_t)(planes[1] - planes[0])) < 0) {
        return -1;
    }
    /* Black: they may be shown before the first frame */
    for (int i = 0; i < ISP_PICTURES; i++) {
        const struct isp_buffer *picture = &isp->pictures[i];
        size_t uv = picture->uv_offset;

        if (isp_begin_cpu(picture) < 0) {
            return -1;
        }
        memset(picture->data, 0, uv);
        memset((uint8_t *)picture->data + uv, 128, picture->size - uv);
        if (isp_end_cpu(picture) < 0) {
            return -1;
        }
    }
    return 0;
}

static int create_aewb(struct isp *isp)
{
    size_t size = 0;

    isp->aewb_settings = read_file(isp->sensor.aewb_file, &size);
    if (isp->aewb_settings == NULL) {
        return -1;
    }
    if (isp->sensor.blue_first
        && exchange_balance(isp->aewb_settings, size) < 0) {
        fprintf(stderr, "ISP: %s cannot be used for BGGR\n",
                isp->sensor.aewb_file);
        return -1;
    }
    isp->aewb_config = (tivx_aewb_config_t){
        .sensor_dcc_id = (uint16_t)isp->sensor.dcc_id,
        .sensor_img_phase = isp->sensor.blue_first ? PHASE_BGGR : PHASE_RGGB,
        .awb_mode = ALGORITHM_AUTO,
        .ae_mode = ALGORITHM_OFF,
    };
    aewbCtrlPrms[0].aewb2APrms.awbMode = ALGORITHM_AUTO;
    aewbCtrlPrms[0].aewb2APrms.aeMode = ALGORITHM_OFF;

    if (check(TI_2A_wrapper_create(&isp->aewb, &isp->aewb_config,
                                   isp->aewb_settings, (uint32_t)size),
              "start the white balance") < 0) {
        return -1;
    }
    isp->aewb_ready = true;
    return 0;
}

static int create_graph(struct isp *isp)
{
    /* Before the first statistics: no white balance */
    for (int i = 0; i < 4; i++) {
        isp->values.wb_gains[i] = WB_GAIN_ONE;
    }
    isp->values.awb_valid = 1;
    isp->values.color_temperature = 5000;
    isp->aewb_values = vxCreateUserDataObject(isp->context,
                                              "tivx_ae_awb_params_t",
                                              sizeof(isp->values),
                                              &isp->values);
    isp->statistics = vxCreateUserDataObject(isp->context, "tivx_h3a_data_t",
                                             sizeof(tivx_h3a_data_t), NULL);
    if (check_object(isp->aewb_values, "the values of the white balance") < 0
        || check_object(isp->statistics, "the statistics") < 0) {
        return -1;
    }

    isp->graph = vxCreateGraph(isp->context);
    if (check_object(isp->graph, "the graph") < 0) {
        return -1;
    }
    isp->node = tivxVpacVissNode(isp->graph, isp->config, isp->aewb_values,
                                 isp->viss_settings, isp->raw, NULL, NULL,
                                 isp->nv12, NULL, NULL, isp->statistics,
                                 NULL, NULL, NULL);
    if (check_object(isp->node, "the ISP node") < 0) {
        return -1;
    }
    if (check(vxSetNodeTarget(isp->node, VX_TARGET_STRING,
                              TIVX_TARGET_VPAC_VISS1),
              "select the ISP") < 0) {
        return -1;
    }
    if (check(vxVerifyGraph(isp->graph), "verify the graph") < 0) {
        return -1;
    }
    /* Only now: the graph is checked with the memory of the library */
    return create_raw_buffers(isp) < 0 || create_pictures(isp) < 0 ? -1 : 0;
}

struct isp *isp_open(const struct isp_sensor *sensor, int width, int height)
{
    struct isp *isp;

    if (check_firmware() < 0) {
        return NULL;
    }
    isp = calloc(1, sizeof(*isp));
    if (isp == NULL) {
        perror("ISP");
        return NULL;
    }
    isp->sensor = *sensor;
    isp->width = (vx_uint32)width;
    isp->height = (vx_uint32)height;

    if (check(appInit(), "start the library") < 0) {
        goto error;
    }
    isp->library_ready = true;
    /* It creates the locks that the white balance uses */
    if (check(IttRemoteServer_Init(), "start the tuning service") < 0) {
        goto error;
    }
    isp->service_ready = true;
    isp->context = vxCreateContext();
    if (check_object(isp->context, "the OpenVX context") < 0) {
        goto error;
    }
    tivxHwaLoadKernels(isp->context);
    isp->kernels_loaded = true;

    if (create_settings(isp) < 0 || create_images(isp) < 0
        || create_aewb(isp) < 0 || create_graph(isp) < 0) {
        goto error;
    }
    return isp;

error:
    isp_close(isp);
    return NULL;
}

void isp_close(struct isp *isp)
{
    if (isp == NULL) {
        return;
    }
    if (isp->node != NULL) {
        vxReleaseNode(&isp->node);
    }
    if (isp->graph != NULL) {
        vxReleaseGraph(&isp->graph);
    }
    if (isp->aewb_ready) {
        TI_2A_wrapper_delete(&isp->aewb);
    }
    free(isp->aewb_settings);
    if (isp->raw != NULL) {
        free_buffers((vx_reference)isp->raw, isp->raw_buffers,
                     ISP_RAW_BUFFERS);
        tivxReleaseRawImage(&isp->raw);
    }
    if (isp->nv12 != NULL) {
        free_buffers((vx_reference)isp->nv12, isp->pictures, ISP_PICTURES);
        vxReleaseImage(&isp->nv12);
    }
    if (isp->config != NULL) {
        vxReleaseUserDataObject(&isp->config);
    }
    if (isp->viss_settings != NULL) {
        vxReleaseUserDataObject(&isp->viss_settings);
    }
    if (isp->aewb_values != NULL) {
        vxReleaseUserDataObject(&isp->aewb_values);
    }
    if (isp->statistics != NULL) {
        vxReleaseUserDataObject(&isp->statistics);
    }
    if (isp->kernels_loaded) {
        tivxHwaUnLoadKernels(isp->context);
    }
    if (isp->context != NULL) {
        vxReleaseContext(&isp->context);
    }
    if (isp->service_ready) {
        IttRemoteServer_DeInit();
    }
    if (isp->library_ready) {
        appDeInit();
    }
    free(isp);
}

const struct isp_buffer *isp_raw_buffer(const struct isp *isp,
                                        unsigned int index)
{
    return &isp->raw_buffers[index];
}

const struct isp_buffer *isp_picture(const struct isp *isp,
                                     unsigned int index)
{
    return &isp->pictures[index];
}

/* Compute the white balance of the next frame */
static int update_aewb(struct isp *isp)
{
    sensor_config_get no_limits = { 0 };
    sensor_config_set unused;
    vx_map_id map;
    void *data = NULL;
    int32_t status;

    if (check(vxMapUserDataObject(isp->statistics, 0, sizeof(tivx_h3a_data_t),
                                  &map, &data, VX_READ_ONLY,
                                  VX_MEMORY_TYPE_HOST, 0),
              "map the statistics") < 0) {
        return -1;
    }
    isp->aewb.ae_awb_result_prev = isp->values;
    status = TI_2A_wrapper_process(&isp->aewb, &isp->aewb_config, data,
                                   &no_limits, &isp->values, &unused);
    if (check(vxUnmapUserDataObject(isp->statistics, map),
              "unmap the statistics") < 0) {
        return -1;
    }
    return check(status, "compute the white balance");
}

int isp_process(struct isp *isp, unsigned int raw, unsigned int picture,
                const struct isp_exposure *exposure,
                struct isp_result *result)
{
    tivx_ae_awb_params_t input = isp->values;
    struct timespec start;

    if (use_buffer((vx_reference)isp->raw, &isp->raw_buffers[raw]) < 0
        || use_buffer((vx_reference)isp->nv12,
                      &isp->pictures[picture]) < 0) {
        return -1;
    }
    input.exposure_time = exposure->time_us;
    input.analog_gain = exposure->gain;
    input.ae_valid = 1;
    input.awb_valid = 1;
    if (check(vxCopyUserDataObject(isp->aewb_values, 0, sizeof(input), &input,
                                   VX_WRITE_ONLY, VX_MEMORY_TYPE_HOST),
              "set the white balance") < 0) {
        return -1;
    }

    clock_gettime(CLOCK_MONOTONIC, &start);
    if (check(vxProcessGraph(isp->graph), "process the frame") < 0) {
        return -1;
    }
    result->process_us = elapsed_us(&start);

    clock_gettime(CLOCK_MONOTONIC, &start);
    if (update_aewb(isp) < 0) {
        return -1;
    }
    result->aewb_us = elapsed_us(&start);

    result->color_temperature = isp->values.color_temperature;
    for (int i = 0; i < 4; i++) {
        result->wb_gains[i] = isp->values.wb_gains[i];
    }
    return 0;
}
