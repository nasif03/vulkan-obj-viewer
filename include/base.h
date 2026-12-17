#ifndef BASE_H
#define BASE_H

#include <cstdint>
#include <cstdio>

typedef int8_t      i8;
typedef int16_t     i16;
typedef int32_t     i32;
typedef int64_t     i64;
typedef uint8_t     u8;
typedef uint16_t    u16;
typedef uint32_t    u32;
typedef uint64_t    u64;
typedef float       f32;
typedef double      f64;

const u64 KB = 1024ULL;
const u64 MB = 1024ULL * 1024ULL;
const u64 GB = 1024ULL * 1024ULL * 1024ULL;

#define VK_CHECK(call)  \
    do {                \
        VkResult res_ = call;           \
        if (res_ != VK_SUCCESS) {       \
            fprintf(stderr, "Vulkan error: %d at %s:%d %s.\n", res_, __FILE__, __LINE__, #call);   \
            exit(1);    \
        }               \
    } while (0)         \

#define VK_CHECK_SWAPCHAIN(call) \
    do \
    { \
        VkResult res_ = call; \
        assert(res_ == VK_SUCCESS || res_ == VK_SUBOPTIMAL_KHR || res_ == VK_ERROR_OUT_OF_DATE_KHR); \
    } while (0)

#define CHECK(call)		\
    do {				\
    	bool res_ = call;				\
    	if (res_ == false) {			\
    		fprintf(stderr, "Error: %d at %s:%d %s.\n", res_, __FILE__, __LINE__, #call);	\
    	}				\
    } while (0)


#include <sys/stat.h>
u64 get_file_size(FILE* fp) {
    struct __stat64 st;
    if (_fstat64(_fileno(fp), &st) != 0) {
        return -1;
    }
    return (u64)st.st_size;
}

#endif