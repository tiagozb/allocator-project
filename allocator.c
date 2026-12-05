#include "allocator.h"

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define PATTERN_SIZE 5u /* Defines the size in bytes of the pattern we detect from the heap */
#define ALIGNMENT 40u /* Data pointers must be a multiple of 40 away from the heap start */

#define FREE 0u /* Block state: non-damaged free memory */
#define ALLOCATED 1u /* Block state: non-damaged allocated memory */
#define QUARANTINED 2u /* Block state: damaged memory */

#define ALIGN_UP(x) ((((x) + ALIGNMENT - 1) / ALIGNMENT) * ALIGNMENT) /* Bring a number to the next highest multiple of 40 */
#define ALIGN_DOWN(x) (((x) / ALIGNMENT) * ALIGNMENT) /* Bring a number to the next lowest multiple of 40 */

static uint8_t *heap = NULL;
static size_t heap_size = 0;

typedef struct {

    size_t next; /* Offset to the next block, sentinel value is end of heap */
    size_t prev; /* Offset to the previous block, sentinel value is start of heap */

    size_t data_size; /* For an allocated block, the size of the requested space */
    uint32_t state; /* To determine a block's current state */

    uint32_t metadata_checksum; /* To validate the metadata for a block */
    uint32_t payload_checksum; /* To validate an allocated block's data */

} BlockHeader;

typedef struct {

    uint8_t pattern[PATTERN_SIZE];
    uint32_t checksum;

} PatternStorage;

_Static_assert(sizeof(BlockHeader) <= ALIGNMENT, "Error: Header exceeds 40 bytes");
_Static_assert(sizeof(PatternStorage) <= ALIGNMENT, "Error: Pattern storage exceeds 40 bytes");
_Static_assert(ALIGNMENT % PATTERN_SIZE == 0, "Error: Pattern doesn't fit in alignment");

/* HELPER FUNCTIONS */

static size_t payload_capacity(BlockHeader header) {
    return header.next - ALIGNMENT;
}

static uint32_t checksum(void *ptr, size_t len) {
    uint32_t crc = 0xffffffff;
    for (size_t i = 0; i < len; i++) {
        uint8_t byte = ((uint8_t *)ptr)[i];
        crc = crc ^ byte;
        for (uint8_t j = 8; j > 0; --j) {
            crc = (crc >> 1) ^ (0xEDB88320 & (-(crc & 1)));
        }
    }
    return crc ^ 0xffffffff;
}

static void restore_pattern(void *ptr, size_t len, uint8_t *pattern) {
    uint8_t *byte = (uint8_t *)ptr;
    for (size_t i = 0; i < len; i++) {
        byte[i] = pattern[i % PATTERN_SIZE];
    }
}

static bool valid_pattern(void *ptr, size_t len, uint8_t *pattern) {
    uint8_t *byte = (uint8_t *)ptr;
    for (size_t i = 0; i < len; i++) {
        if (byte[i] != pattern[i % PATTERN_SIZE]) {
            return false;
        }
    }
    return true;
}

static bool valid_pattern_storage(PatternStorage pattern_storage) {
    return checksum(pattern_storage.pattern, PATTERN_SIZE) == pattern_storage.checksum;
}

static bool valid_metadata(BlockHeader header) {
    return checksum(&header, offsetof(BlockHeader, metadata_checksum)) == header.metadata_checksum;
}

static void validate_free_block(BlockHeader *header, void *payload, void *pattern) {

    /* Checks the pattern of a free block for corruption. */
    /* Sets state to quarantined and saves the header in heap if corrupted */

    uint8_t *byte = (uint8_t *)payload;
    if (!valid_pattern(byte, payload_capacity(*header), pattern)) {
        header->state = QUARANTINED;
        header->metadata_checksum = checksum(header, offsetof(BlockHeader, metadata_checksum));
        memcpy(byte - ALIGNMENT, header, sizeof(BlockHeader));

    }
}

static void validate_allocated_block(BlockHeader *header, void *payload) {

    /* Checks the payload checksum of an allocated block for corruption. */
    /* Sets state to quarantined and saves the header in heap if corrupted */

    uint8_t *byte = (uint8_t *)payload;
    if (header->payload_checksum != checksum(byte, payload_capacity(*header))){
        header->state = QUARANTINED;
        header->metadata_checksum = checksum(header, offsetof(BlockHeader, metadata_checksum));
        memcpy(byte - ALIGNMENT, header, sizeof(BlockHeader));
    }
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

    PatternStorage pattern_storage = {0};
    memcpy(pattern_storage.pattern, pattern, PATTERN_SIZE);

    pattern_storage.checksum = checksum(heap, PATTERN_SIZE);

    memcpy(heap, &pattern_storage, sizeof(PatternStorage));

    /* Writing first block */

    BlockHeader head = {0};

    head.next = heap_size - ALIGNMENT;
    head.prev = ALIGNMENT;

    head.state = FREE;

    head.metadata_checksum = checksum(&head, offsetof(BlockHeader, metadata_checksum));

    memcpy(heap + ALIGNMENT, &head, sizeof(BlockHeader));

    return 0;
}

void *mm_malloc(size_t data_size) {

    if (data_size == 0 || heap == NULL) return NULL;

    size_t heap_offset = ALIGNMENT;

    PatternStorage pattern_storage = {0};
    memcpy(&pattern_storage, heap, sizeof(PatternStorage));

    if (!valid_pattern_storage(pattern_storage)) return NULL;

    while (heap_offset < heap_size) {

        BlockHeader header = {0};
        memcpy(&header, heap + heap_offset, sizeof(BlockHeader));

        if (!valid_metadata(header)) {
            /* If metadata is corrupted, moves along the heap until it finds a valid header */
            heap_offset += ALIGNMENT;
            continue;
        }
        
        if (header.state != FREE || data_size > payload_capacity(header)) {
            heap_offset += header.next;
            continue;
        }

        validate_free_block(&header, heap + heap_offset + ALIGNMENT, pattern_storage.pattern);

        if (header.state == QUARANTINED) {
            heap_offset += header.next;
            continue;
        }

        size_t space = payload_capacity(header) - ALIGN_UP(data_size);

        header.data_size = data_size;
        header.state = ALLOCATED;

        /* Block splitting logic */

        if (space >= 2 * ALIGNMENT) {

            BlockHeader split_header = {0};

            split_header.next = space;
            split_header.prev = header.next - space;
            split_header.state = FREE;

            header.next -= space;
            
            /* Updating next block after splitting */

            if (heap_offset + header.next + split_header.next < heap_size) {

                BlockHeader next_header = {0};
                memcpy(&next_header, heap + heap_offset + header.next + split_header.next, sizeof(BlockHeader));

                if (valid_metadata(next_header)) {
                    next_header.prev = space;
                    next_header.metadata_checksum = checksum(&next_header, offsetof(BlockHeader, metadata_checksum));
                    memcpy(heap + heap_offset + header.next + split_header.next, &next_header, sizeof(BlockHeader));
                }
            }   
            split_header.metadata_checksum = checksum(&split_header, offsetof(BlockHeader, metadata_checksum));
            memcpy(heap + heap_offset + header.next, &split_header, sizeof(BlockHeader));   
        }
        
        header.metadata_checksum = checksum(&header, offsetof(BlockHeader, metadata_checksum));
        header.payload_checksum = checksum(heap + heap_offset + ALIGNMENT, payload_capacity(header));
        memcpy(heap + heap_offset, &header, sizeof(BlockHeader));

        return heap + heap_offset + ALIGNMENT;
    }
    return NULL;
}

size_t mm_read(void *ptr, size_t offset, void *buf, size_t len) {
    
    if (len == 0) return 0;

    uint8_t *byte = (uint8_t *)ptr;

    if (byte == NULL || byte < heap + 2 * ALIGNMENT || byte >= heap + heap_size) return 0;

    BlockHeader header = {0};
    memcpy(&header, byte - ALIGNMENT, sizeof(BlockHeader));

    if (!valid_metadata(header) || header.state != ALLOCATED ||
         offset > header.data_size || len > header.data_size - offset) return 0;

    validate_allocated_block(&header, byte);

    if (header.state == QUARANTINED) return 0;

    uint8_t *read = byte + offset;
    memcpy((uint8_t *)buf, read, len);

    return len;
}

size_t mm_write(void *ptr, size_t offset, const void *src, size_t len) {

    if (len == 0) return 0;

    uint8_t *byte = (uint8_t *)ptr;

    if (byte == NULL || byte < heap + 2 * ALIGNMENT || byte >= heap + heap_size) return 0;

    BlockHeader header = {0};
    memcpy(&header, byte - ALIGNMENT, sizeof(BlockHeader));

    if (!valid_metadata(header) || header.state != ALLOCATED ||
         offset > header.data_size || len > header.data_size - offset) return 0;

    validate_allocated_block(&header, byte);

    if (header.state == QUARANTINED) return 0;

    uint8_t *write = byte + offset;
    memcpy(write, (uint8_t *)src, len);

    header.payload_checksum = checksum(byte, payload_capacity(header));
    memcpy(byte - ALIGNMENT, &header, sizeof(BlockHeader));

    return len;
}

void mm_free(void *ptr) {
    
    uint8_t *byte = (uint8_t *)ptr;

    if (byte == NULL || byte < heap + 2 * ALIGNMENT || byte >= heap + heap_size) return;

    BlockHeader header = {0};
    memcpy(&header, byte - ALIGNMENT, sizeof(BlockHeader));

    if (!valid_metadata(header) || header.state != ALLOCATED) return;

    validate_allocated_block(&header, byte);

    if (header.state == QUARANTINED) return;

    PatternStorage pattern_storage = {0};
    memcpy(&pattern_storage, heap, sizeof(PatternStorage));

    if (!valid_pattern_storage(pattern_storage)) return;
    
    restore_pattern(byte, payload_capacity(header), pattern_storage.pattern);

    header.state = FREE;
    header.metadata_checksum = checksum(&header, offsetof(BlockHeader, metadata_checksum));
    memcpy(byte - ALIGNMENT, &header, sizeof(BlockHeader));

    /* Coalescing logic */

    if (byte - ALIGNMENT + header.next >= heap + heap_size) goto coalesce_prev;

    BlockHeader next_header = {0};
    memcpy(&next_header, byte - ALIGNMENT + header.next, sizeof(BlockHeader));

    if (!valid_metadata(next_header) || next_header.state != FREE) goto coalesce_prev;

    validate_free_block(&next_header, byte + header.next, pattern_storage.pattern);

    if (next_header.state == QUARANTINED) goto coalesce_prev;

    restore_pattern(byte - ALIGNMENT + header.next, sizeof(BlockHeader), pattern_storage.pattern);
    header.next += next_header.next;
    header.metadata_checksum = checksum(&header, offsetof(BlockHeader, metadata_checksum));
    memcpy(byte - ALIGNMENT, &header, sizeof(BlockHeader));

    if (byte - ALIGNMENT + header.next < heap + heap_size) {

        BlockHeader final_header = {0};
        memcpy(&final_header, byte - ALIGNMENT + header.next, sizeof(BlockHeader));

        if (valid_metadata(final_header)) {
            final_header.prev = header.next;
            final_header.metadata_checksum = checksum(&final_header, offsetof(BlockHeader, metadata_checksum));
            memcpy(byte - ALIGNMENT + header.next, &final_header, sizeof(BlockHeader));
        }
    }

    coalesce_prev: 

    if (byte - ALIGNMENT - header.prev < heap + ALIGNMENT) return;

    BlockHeader prev_header = {0};
    memcpy(&prev_header, byte - ALIGNMENT - header.prev, sizeof(BlockHeader));

    if (!valid_metadata(prev_header) || prev_header.state != FREE) return;

    validate_free_block(&prev_header, byte - header.prev, pattern_storage.pattern);

    if (prev_header.state == QUARANTINED) return;

    restore_pattern(byte - ALIGNMENT, sizeof(BlockHeader), pattern_storage.pattern);
    prev_header.next += header.next;
    prev_header.metadata_checksum = checksum(&prev_header, offsetof(BlockHeader, metadata_checksum));
    memcpy(byte - ALIGNMENT - header.prev, &prev_header, sizeof(BlockHeader));

    if (byte - ALIGNMENT + header.next  < heap + heap_size) {

        BlockHeader final_header = {0};
        memcpy(&final_header, byte - ALIGNMENT + header.next, sizeof(BlockHeader));

        if (valid_metadata(final_header)) {
            final_header.prev = prev_header.next;
            final_header.metadata_checksum = checksum(&final_header, offsetof(BlockHeader, metadata_checksum));
            memcpy(byte - ALIGNMENT + header.next, &final_header, sizeof(BlockHeader));
        }
    }
}

/* ADVANCED FUNCTIONALITY */

void *mm_realloc(void *ptr, size_t size) {

    uint8_t *byte = (uint8_t *)ptr;

    if (byte == NULL || byte < heap + 2 * ALIGNMENT || byte >= heap + heap_size || size == 0) return NULL;

    BlockHeader header = {0};
    memcpy(&header, byte - ALIGNMENT, sizeof(BlockHeader));

    PatternStorage pattern_storage = {0};
    memcpy(&pattern_storage, heap, sizeof(PatternStorage));

    if (!valid_pattern_storage(pattern_storage)) return NULL;

    if (!valid_metadata(header) || header.state != ALLOCATED) return 0;

    validate_allocated_block(&header, byte);

    if (header.state == QUARANTINED) return NULL;

    if (byte - ALIGNMENT + header.next >= heap + heap_size) goto split_block;

    BlockHeader next_header = {0};
    memcpy(&next_header, byte - ALIGNMENT + header.next, sizeof(BlockHeader));

    if (!valid_metadata(next_header) || next_header.state != FREE) goto split_block;

    validate_free_block(&next_header, byte + header.next, pattern_storage.pattern);

    if (next_header.state == QUARANTINED || size > payload_capacity(header) + next_header.next) goto split_block;

    restore_pattern(byte - ALIGNMENT + header.next, sizeof(BlockHeader), pattern_storage.pattern);

    header.next += next_header.next;
    header.metadata_checksum = checksum(&header, offsetof(BlockHeader, metadata_checksum));
    memcpy(byte - ALIGNMENT, &header, sizeof(BlockHeader));

    if (byte - ALIGNMENT + header.next < heap + heap_size) {

        BlockHeader final_header = {0};
        memcpy(&final_header, byte - ALIGNMENT + header.next, sizeof(BlockHeader));

        if (!valid_metadata(final_header)) goto split_block;

        final_header.prev = header.next;
        final_header.metadata_checksum = checksum(&final_header, offsetof(BlockHeader, metadata_checksum));
        memcpy(byte - ALIGNMENT + header.next, &final_header, sizeof(BlockHeader));
    }

    split_block:

    if (size <= payload_capacity(header)) {

        header.data_size = size;  
        size_t space = payload_capacity(header) - ALIGN_UP(size);

        if (space >= 2 * ALIGNMENT) {

            BlockHeader split_header = {0};

            split_header.next = space;
            split_header.prev = header.next - space;
            split_header.state = FREE;

            header.next -= space;
            
            /* Updating next block after splitting */

            if (byte - ALIGNMENT + header.next + split_header.next < heap + heap_size) {

                BlockHeader next_header = {0};
                memcpy(&next_header, byte - ALIGNMENT + header.next + split_header.next, sizeof(BlockHeader));

                if (valid_metadata(next_header)) {
                    next_header.prev = space;
                    next_header.metadata_checksum = checksum(&next_header, offsetof(BlockHeader, metadata_checksum));
                    memcpy(byte - ALIGNMENT + header.next + split_header.next, &next_header, sizeof(BlockHeader));
                }
            }   
            restore_pattern(byte + header.next, payload_capacity(split_header), pattern_storage.pattern);
            split_header.metadata_checksum = checksum(&split_header, offsetof(BlockHeader, metadata_checksum));
            memcpy(byte - ALIGNMENT + header.next, &split_header, sizeof(BlockHeader));   
        }
        
        header.metadata_checksum = checksum(&header, offsetof(BlockHeader, metadata_checksum));
        header.payload_checksum = checksum(byte, payload_capacity(header));
        memcpy(byte - ALIGNMENT, &header, sizeof(BlockHeader));

        return ptr;
    }

    uint8_t *new_ptr = (uint8_t *)mm_malloc(size);

    size_t test = mm_write(new_ptr, 0, ptr, header.data_size);
    
    if (test == 0) return NULL;

    mm_free(ptr);

    return new_ptr;
}