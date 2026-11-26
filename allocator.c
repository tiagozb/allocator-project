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

    size_t next; /* Offset to the next block, or 0 if at end */
    size_t prev; /* Offset to the previous block, or 0 if at start */

    size_t size; /* For a free block, the size of the available space, for an allocated block, the size of the data requested */
    uint32_t free; /* To determine a free or allocated block */
    uint32_t id; /* To detect a valid pointer for a given memory block */

    uint32_t metadata_checksum; /* To validate the metadata for a block */
    uint32_t payload_checksum; /* To validate the block's data on read */

} BlockHeader;

typedef struct {

    uint8_t pattern[PATTERN_SIZE];
    uint32_t pattern_checksum;

} HeapPattern;

_Static_assert(sizeof(BlockHeader) <= ALIGNMENT, "Error: Header is more than 40 bytes");
_Static_assert(sizeof(HeapPattern) <= ALIGNMENT, "Error: Pattern storage is more than 40 bytes")


/* MAIN FUNCTIONS */

int mm_init(uint8_t *heap_init, size_t heap_size_init) {
    size_t min_heap_size = 3 * ALIGNMENT;

    if (heap_init == NULL || heap_size_init < min_heap_size) return -1;

    heap = heap_init;
    heap_size = ALIGN_DOWN(heap_size_init);

    BlockHeader head = {0};

    head.next = 0;
    head.prev = 0;

    head.size = heap_size - 2 * ALIGNMENT;
    head.id = HEADER_ID;
    head.free = true;

    memcpy(heap + ALIGNMENT, &head, sizeof(BlockHeader));

    return 0;
}

void *mm_malloc(size_t data_size) {

    if (data_size == 0) return NULL;

    BlockHeader header = {0};
    memcpy(&header, heap + ALIGNMENT, sizeof(BlockHeader));

    size_t heap_offset = ALIGNMENT;

    while (heap_offset < heap_size) {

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

                header.next = split_header.prev;
                
                memcpy(heap + heap_offset + header.next, &split_header, sizeof(BlockHeader));

            }

            memcpy(heap + heap_offset, &header, sizeof(BlockHeader));

            return &header + ALIGNMENT;
        }

        if (header.next == 0) return NULL;

        heap_offset += header.next;
    }
    
    return NULL;
}

size_t mm_read(void *ptr, size_t offset, void *buf, size_t len) {

    BlockHeader header = {0};
    memcpy(&header, (uint8_t *)ptr - ALIGNMENT, sizeof(BlockHeader));

    if (header.id != HEADER_ID || header.size < offset + len || header.free) return 0;

    uint8_t *read = (uint8_t *)ptr + offset;
    memcpy((uint8_t *)buf, read, len);
    return len;

}

size_t mm_write(void *ptr, size_t offset, const void *src, size_t len) {

    BlockHeader header = {0};
    memcpy(&header, (uint8_t *)ptr - ALIGNMENT, sizeof(BlockHeader));

    if (header.id != HEADER_ID || header.size < offset + len || header.free) return 0;

    uint8_t *write = (uint8_t *)ptr + offset;
    memcpy(write, (uint8_t *)src, len);
    return len;

}

void mm_free(void *ptr) {
 
    BlockHeader header = {0};
    memcpy(&header, (uint8_t *)ptr - ALIGNMENT, sizeof(BlockHeader));

    if (header.id != HEADER_ID || header.free) return;

    /* Coalescing logic */

    if (header )
    BlockHeader next_header = {0};
    
    BlockHeader prev_header = {0};

}

/* HELPER FUNCTIONS */