#ifndef MEMKERNEL_COMM_H
#define MEMKERNEL_COMM_H

typedef struct _COPY_MEMORY
{
	pid_t pid;
	uintptr_t addr;
	void *buffer;
	size_t size;
} COPY_MEMORY, *PCOPY_MEMORY;

typedef struct _MODULE_BASE
{
	pid_t pid;
	char *name;
	uintptr_t base;
} MODULE_BASE, *PMODULE_BASE;


typedef struct _HIDE_PROC
{
	pid_t pid;
	int action;
} HIDE_PROC, *PHIDE_PROC;



enum HIDE_ACTION
{
	ACTION_HIDE = 1,
	ACTION_UNHIDE = 2,
	ACTION_CLEAR = 3,
};

// --- New Touch Input Structures ---

// For OP_TOUCH_SET_MODE
enum TOUCH_MODE {
    TOUCH_MODE_DISABLED = 0,      // Hook installed but inactive
    TOUCH_MODE_FILTER_MODIFY = 1, // Intercept and modify real events
    TOUCH_MODE_EXCLUSIVE_INJECT = 2, // Block real events, inject from buffer
};

typedef struct _TOUCH_MODE_CTL {
    enum TOUCH_MODE mode;
} TOUCH_MODE_CTL, *PTOUCH_MODE_CTL;

// For the mmap shared buffer
#define TOUCH_BUFFER_POINTS 256 // Number of points in the ring buffer

enum TOUCH_ACTION {
    TOUCH_ACTION_DOWN,
    TOUCH_ACTION_UP,
    TOUCH_ACTION_MOVE,
};

typedef struct _TOUCH_POINT {
    enum TOUCH_ACTION action;
    unsigned int slot;
    int x;
    int y;
} TOUCH_POINT, *PTOUCH_POINT;

// The layout of the shared memory region

typedef struct _TOUCH_SHARED_BUFFER {
    volatile unsigned int head; // Written by user, read by kernel
    volatile unsigned int tail; // Written by kernel, read by user
    TOUCH_POINT points[TOUCH_BUFFER_POINTS];
} TOUCH_SHARED_BUFFER, *PTOUCH_SHARED_BUFFER;

enum OPERATIONS
{
	OP_INIT_KEY = 0x30000,
	OP_READ_MEM = 0x30001,
	OP_WRITE_MEM = 0x30002,
	OP_MODULE_BASE = 0x30003,
	OP_HIDE_PROC = 0x30004,
	// --- New Touch Input Operations ---
    OP_TOUCH_HOOK_INSTALL = 0x30005,
    OP_TOUCH_HOOK_UNINSTALL = 0x30006,
    OP_TOUCH_SET_MODE = 0x30007,
    OP_TOUCH_NOTIFY = 0x30008,
    OP_TOUCH_CLEAN_STATE = 0x30009,
};

#endif /* MEMKERNEL_COMM_H */
