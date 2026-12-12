#ifndef SOURCE_STUDY_BL_CONFIG_H
#define SOURCE_STUDY_BL_CONFIG_H

#include "main.h"
#include <stddef.h>

#define BL_APP_ADDRESS       0x08008000UL
#define BL_APP_SIZE          (224U * 1024U)
#define BL_DOWNLOAD_ADDRESS  0x08040000UL
#define BL_FLAG_ADDRESS      0x08078000UL
#define BL_PAGE_SIZE         2048U
#define BL_RECORD_MAGIC      0x424F4F54UL
#define BL_VERSION           0x0100U
#define BL_HEAD              0xAAU
#define BL_PAYLOAD_MAX       128U
#define BL_FRAME_MAX         (BL_PAYLOAD_MAX + 7U)
#define BL_CMD_START          0x10U
#define BL_CMD_DATA           0x11U
#define BL_CMD_END            0x12U
#define BL_CMD_QUERY          0x13U
#define BL_CMD_JUMP           0x14U
#define BL_CMD_ACK            0x90U
#define BL_CMD_NACK           0x9FU
#define BL_CMD_STATUS         0x93U
#define BL_STATE_EMPTY        0U
#define BL_STATE_NORMAL       1U
#define BL_STATE_PENDING      2U
#define BL_STATE_DOWNLOAD     3U

/** @brief Fixed ARM layout; CRC covers the first 12 bytes, excluding itself. */
typedef struct
{
    uint32_t magic;
    uint32_t image_size;
    uint16_t image_crc;
    uint16_t state;
    uint16_t record_crc;
    uint16_t reserved;
} BL_Record_t;

_Static_assert(sizeof(BL_Record_t) == 16U, "Unexpected boot record layout");
_Static_assert(offsetof(BL_Record_t, record_crc) == 12U, "Unexpected CRC offset");

#endif /* SOURCE_STUDY_BL_CONFIG_H */
