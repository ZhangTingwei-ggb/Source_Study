#ifndef SOURCE_STUDY_CUSTOM_PROTOCOL_H
#define SOURCE_STUDY_CUSTOM_PROTOCOL_H

#include "app_shared.h"

#define CPROTO_HEAD          0xAAU
#define CPROTO_CMD_UPLOAD    0x01U
#define CPROTO_CMD_SET       0x02U
#define CPROTO_CMD_QUERY     0x03U
#define CPROTO_FW_VERSION    0x0100U
#define CPROTO_MAX_DATA      32U

typedef struct
{
    uint8_t buffer[CPROTO_MAX_DATA + 6U];
    uint8_t length;
    uint8_t expected_length;
} CProto_Parser_t;

uint16_t CProto_BuildFrame(uint8_t device_id, uint8_t command,
                           const uint8_t *p_data, uint8_t length,
                           uint8_t *p_output, uint16_t capacity);
uint16_t CProto_BuildUpload(const SensorData_t *p_sample,
                            uint8_t *p_output, uint16_t capacity);
void CProto_ParserInit(CProto_Parser_t *p_parser);
uint8_t CProto_InFrame(const CProto_Parser_t *p_parser);
/** @return Response length, or zero while incomplete/rejected/no response. */
uint16_t CProto_ParseByte(CProto_Parser_t *p_parser, uint8_t value,
                          uint8_t *p_response, uint16_t capacity);

#endif /* SOURCE_STUDY_CUSTOM_PROTOCOL_H */
