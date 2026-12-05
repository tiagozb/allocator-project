```text
My design is an implicit free-list allocator[^csapp], which separates the heap into blocks of memory which can be used to store user data. Each block has a 40 byte header, which contains metadata such as the next and previous block locations, allocation size, block state and checksums. 
```
![Solution Design](./solution_design.jpg)
```text
My allocator uses first-fit allocation[^csapp], which works by iterating through each block header on malloc and allocating the first free block that is large enough to the user, returning a null pointer if there is no available space. Once a block is found, a new free block is created with available space that is not needed for the user. Padding is kept between the user data and the next block to maintain a 40 byte alignment. On calling free, my allocator performs coalescing[^csapp], where adjacent free blocks are joined together to make one large free block, which is available to be allocated. Coalescing[^csapp] is performed in O(1) time with the use of a doubly linked free-list. The first 40 bytes of the heap are used to store the initial 5-byte pattern detected by the heap, as well as its checksum. The next 40 bytes are used for the first header. 40 byte headers are used to maintain alignment.
```
```text
To handle fault detection and containment, my solution uses CRC32 checksums, which are calculated to validate a block's metadata (and by extension to validate a block pointer) and for the payload data on allocated blocks. In malloc, a failed metadata checksum will cause the allocator to search the heap in 40 byte increments to find the next header. If a payload checksum occurs, or if a free block has an incorrect pattern, the block is set to a quarantined state, and it cannot be used again.
```