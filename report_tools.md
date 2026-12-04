```text
To learn about dynamic memory allocator design, I read section 9.9 of Computer Systems, A Programmer's Perspective. I adapted the solution used in this book, removing footers and instead replacing with a doubly-linked-list header structure to implement O(1) coalescing for a more simplified implementation

To implement the checksums for fault detection,

AI tools were used to write the tests used in the quantitative analysis of my allocator. They were also used for occasional debugging and research during the design of the code.
```