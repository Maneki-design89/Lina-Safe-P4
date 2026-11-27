#include "lina_mjpeg_frame.h"

#define JPEG_HEADER_LIMIT 8192U

static unsigned jpeg_u16(const uint8_t *bytes)
{
    return ((unsigned)bytes[0] << 8) | bytes[1];
}

bool lina_mjpeg_envelope_ok(const uint8_t *data, size_t length, size_t capacity,
                           unsigned expected_width, unsigned expected_height)
{
    if (data == NULL || length < 4 || length > capacity ||
        expected_width == 0 || expected_height == 0 ||
        data[0] != 0xff || data[1] != 0xd8 ||
        data[length - 2] != 0xff || data[length - 1] != 0xd9) {
        return false;
    }

    const size_t scan_end = length - 2;
    const size_t header_end = scan_end < JPEG_HEADER_LIMIT ? scan_end : JPEG_HEADER_LIMIT;
    unsigned components = 0;
    bool has_quantization = false;
    size_t offset = 2;
    while (offset < header_end && data[offset] == 0xff) {
        /* Ignore fill bytes, bounded by the same limit as the segment walk. */
        do {
            ++offset;
        } while (offset < header_end && data[offset] == 0xff);
        if (header_end - offset < 3) {
            return false;
        }

        const uint8_t marker = data[offset++];
        const unsigned segment_length = jpeg_u16(data + offset);
        if (segment_length < 2 || segment_length > header_end - offset) {
            return false;
        }

        const uint8_t *segment = data + offset;
        switch (marker) {
        case 0xc0:  /* SOF0: baseline DCT */
            if (components != 0 || segment_length < 8 || segment[2] != 8 ||
                jpeg_u16(segment + 3) != expected_height ||
                jpeg_u16(segment + 5) != expected_width) {
                return false;
            }
            components = segment[7];
            if ((components != 1 && components != 3) || segment_length != 8 + 3 * components) {
                return false;
            }
            break;
        case 0xda:  /* SOS: complete header and room for scan data */
            return has_quantization && components != 0 && segment_length == 6 + 2 * components &&
                   segment[2] == components && offset + segment_length < scan_end;
        case 0xdb:  /* DQT */
            if (segment_length < 67) {
                return false;
            }
            has_quantization = true;
            break;
        case 0xc4:  /* DHT: some MJPEG cameras omit their standard tables */
        case 0xdd:  /* DRI */
        case 0xfe:  /* COM */
            break;
        default:    /* APP0 through APP15 */
            if (marker < 0xe0 || marker > 0xef) {
                return false;
            }
            break;
        }
        offset += segment_length;
    }
    return false;
}

bool lina_frame_timestamp_fresh(int64_t received_us, int64_t now_us)
{
    return received_us >= 0 && now_us >= received_us &&
           now_us - received_us <= LINA_FRAME_DIAGNOSTIC_MAX_AGE_US;
}
