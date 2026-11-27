#include "allocator.h"

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define PATTERN_SIZE 5 /* Defines the size in bytes of the pattern we detect from the heap */
#define ALIGNMENT 40 /* Data pointers must be a multiple of 40 away from the heap start */

#define HEADER_ID 0x52C4FA9Cu /* To detect a valid pointer for a given memory block */

#define ALIGN_UP(x) ((((x) + ALIGNMENT - 1) / ALIGNMENT) * ALIGNMENT) /* Bring a number to the next highest multiple of 40 */
#define ALIGN_DOWN(x) (((x) / ALIGNMENT) * ALIGNMENT) /* Bring a number to the next lowest multiple of 40 */

static uint8_t *heap = NULL;
static size_t heap_size = 0;

typedef struct {

    size_t next; /* Offset to the next block, or to end of heap if at end */
    size_t prev; /* Offset to the previous block, or start of heap if at start */

    size_t size; /* For a free block, the size of the available space, for an allocated block, the size of the data requested */
    uint32_t free; /* To determine a free or allocated block */
    uint32_t id; /* To detect a valid pointer for a given memory block */

    uint32_t metadata_checksum; /* To validate the metadata for a block */
    uint32_t payload_checksum; /* To validate the block's data on read */

} BlockHeader;

typedef struct {

    uint8_t pattern[PATTERN_SIZE];
    uint32_t checksum;

} HeapPattern;

_Static_assert(sizeof(BlockHeader) <= ALIGNMENT, "Error: Header is more than 40 bytes");
_Static_assert(sizeof(HeapPattern) <= ALIGNMENT, "Error: Pattern storage is more than 40 bytes");

/* CHECKSUM FUNCTION */

uint32_t calculate_checksum(uint8_t *ptr, size_t len) {
    uint32_t crc = 0xffffffff;
    for (size_t i = 0; i < len; i++) {
        uint8_t byte = ptr[i];
        crc = crc ^ byte;
        for (uint8_t j = 8; j > 0; --j) {
            crc = (crc >> 1) ^ (0xEDB88320 & (-(crc & 1)));
        }
    }
    return crc ^ 0xffffffff;
}

/* MAIN FUNCTIONS */

int mm_init(uint8_t *heap_init, size_t heap_size_init) {

    /* Validating initial heap */

    size_t min_heap_size = 3 * ALIGNMENT;

    if (heap_init == NULL || heap_size_init < min_heap_size) return -1;

    heap = heap_init;
    heap_size = ALIGN_DOWN(heap_size_init);

    /* Detecting heap pattern */

    uint8_t pattern[PATTERN_SIZE];
    memcpy(pattern, heap, PATTERN_SIZE);

    HeapPattern heap_pattern = {0};
    memcpy(heap_pattern.pattern, pattern, PATTERN_SIZE);

    heap_pattern.checksum = calculate_checksum(heap, PATTERN_SIZE);

    memcpy(heap, &heap_pattern, sizeof(HeapPattern));

    /* Writing first block */

    BlockHeader head = {0};

    head.next = heap_size - ALIGNMENT;
    head.prev = ALIGNMENT;

    head.size = heap_size - 2 * ALIGNMENT;
    head.free = true;
    head.id = HEADER_ID;

    head.metadata_checksum = calculate_checksum((uint8_t *)&head, offsetof(BlockHeader, metadata_checksum));

    memcpy(heap + ALIGNMENT, &head, sizeof(BlockHeader));

    return 0;
}

void *mm_malloc(size_t data_size) {

    if (data_size == 0) return NULL;

    size_t heap_offset = ALIGNMENT;

    while (heap_offset < heap_size) {

        BlockHeader header = {0};
        memcpy(&header, heap + heap_offset, sizeof(BlockHeader));
        if (header.metadata_checksum != calculate_checksum((uint8_t *)&header, offsetof(BlockHeader, metadata_checksum))) return NULL;

        if (header.free && data_size <= header.size) {

            size_t space = header.size - ALIGN_UP(data_size);

            header.size = data_size;
            header.free = false;

            /* Block splitting logic */

            if (space >= 2 * ALIGNMENT) {

                BlockHeader split_header = {0};

                split_header.next = space;
                split_header.prev = header.next - space;

                split_header.size = space - ALIGNMENT;
                split_header.free = true;
                split_header.id = HEADER_ID;

                header.next -= space;
                
                BlockHeader next_header = {0};

                memcpy(&next_header, heap + heap_offset + header.next + split_header.next, sizeof(BlockHeader));

                if (next_header.id == HEADER_ID) {

                    next_header.prev = space;
                    memcpy(heap + heap_offset + header.next + split_header.next, &next_header, sizeof(BlockHeader));

                }

                memcpy(heap + heap_offset + header.next, &split_header, sizeof(BlockHeader));

            }

            memcpy(heap + heap_offset, &header, sizeof(BlockHeader));

            return heap + heap_offset + ALIGNMENT;
        }

        heap_offset += header.next;

    }
    
    return NULL;
}

size_t mm_read(void *ptr, size_t offset, void *buf, size_t len) {
    
    uint8_t *byte = (uint8_t *)ptr;

    if (byte < heap + 2 * ALIGNMENT || byte > heap + heap_size || byte == NULL) return 0;

    BlockHeader header = {0};
    memcpy(&header, byte - ALIGNMENT, sizeof(BlockHeader));

    if (header.id != HEADER_ID || offset > header.size || len > header.size - offset || header.free) return 0;

    if (header.payload_checksum != calculate_checksum(byte, header.size)) return 0;

    uint8_t *read = byte + offset;
    memcpy((uint8_t *)buf, read, len);

    return len;

}

size_t mm_write(void *ptr, size_t offset, const void *src, size_t len) {

    uint8_t *byte = (uint8_t *)ptr;

    if (byte < heap + 2 * ALIGNMENT || byte > heap + heap_size || byte == NULL) return 0;

    BlockHeader header = {0};
    memcpy(&header, byte - ALIGNMENT, sizeof(BlockHeader));

    if (header.id != HEADER_ID || offset > header.size || len > header.size - offset || header.free) return 0;

    uint8_t *write = byte + offset;
    memcpy(write, (uint8_t *)src, len);

    header.payload_checksum = calculate_checksum(byte, header.size);
    memcpy(byte - ALIGNMENT, &header, sizeof(BlockHeader));

    return len;

}

void mm_free(void *ptr) {
    
    uint8_t *byte = (uint8_t *)ptr;

    if (byte < heap + 2 * ALIGNMENT || byte > heap + heap_size || byte == NULL) return;

    uint8_t *header_ptr = (uint8_t *)byte - ALIGNMENT;

    BlockHeader header = {0};
    memcpy(&header, header_ptr, sizeof(BlockHeader));

    if (header.id != HEADER_ID || header.free) return;

    /* Coalescing logic */

    BlockHeader next_header = {0};
    memcpy(&next_header, header_ptr + header.next, sizeof(BlockHeader));

    BlockHeader prev_header = {0};
    memcpy(&prev_header, header_ptr - header.prev, sizeof(BlockHeader));

    BlockHeader new_header = {0};
    memcpy(&new_header, &header, sizeof(BlockHeader));

    new_header.free = true;

    if (next_header.id == HEADER_ID && next_header.free) new_header.next += next_header.next;

    if (prev_header.id == HEADER_ID && prev_header.free) {

        new_header.next += prev_header.next;
        new_header.prev = prev_header.prev;

        header_ptr -= header.prev;
    }

    new_header.size = new_header.next - ALIGNMENT;

    memcpy(header_ptr, &new_header, sizeof(BlockHeader));

    HeapPattern heap_pattern = {0};
    memcpy(&heap_pattern, heap, sizeof(HeapPattern));

    for (size_t i = 0; i < new_header.size / PATTERN_SIZE; i++) {

        memcpy(header_ptr + ALIGNMENT + PATTERN_SIZE * i, heap_pattern.pattern, PATTERN_SIZE);

    }

    BlockHeader header_after_free = {0};
    memcpy(&header_after_free, header_ptr + new_header.next, sizeof(BlockHeader));

    if (header_after_free.id == HEADER_ID) {

        header_after_free.prev = new_header.next;
        memcpy(header_ptr + new_header.next, &header_after_free, sizeof(BlockHeader));

    }
}
