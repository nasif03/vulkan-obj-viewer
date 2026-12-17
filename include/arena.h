#ifndef ARENA_H
#define ARENA_H

#include <cstdint>

#include <windows.h>

// Arena

typedef struct {
	uint8_t *base_ptr;
	uint64_t reserved_size;
	uint64_t committed_size;
	uint64_t offset;
} Arena;

uint64_t arena_os_page_size() {
	static uint64_t page_size = 0;
	if (page_size != 0) {
		return page_size;
	}

	SYSTEM_INFO info = {};
	GetSystemInfo(&info);
	page_size = info.dwPageSize;
	return page_size;
}

Arena* arena_create(uint64_t reserve_size) {
	Arena* arena = (Arena*)malloc(sizeof(Arena));
	if (arena == NULL) return NULL;

	uint64_t page_size = arena_os_page_size();
	reserve_size = (reserve_size + page_size - 1) / page_size * page_size;

	void* block = VirtualAlloc(NULL, reserve_size, MEM_RESERVE, PAGE_NOACCESS);
	if (block == NULL) {
		free(arena);
		return NULL;
	}

	arena->base_ptr = (uint8_t*)block;
	arena->reserved_size = reserve_size;
	arena->committed_size = 0;
	arena->offset = 0;
	return arena;
}

void* arena_alloc_aligned(Arena* arena, uint64_t size, uint64_t align) {
	if (arena == NULL || size == 0) return NULL;

	uint64_t aligned_offset = arena->offset;

	if (align != 0) {
		uint64_t rem = aligned_offset % align;
		if (rem != 0) {
			aligned_offset += align - rem;
		}
	}

	uint64_t new_offset = aligned_offset + size;

	if (new_offset > arena->reserved_size) {
		return NULL;
	}

	if (new_offset > arena->committed_size) {
		uint64_t page_size = arena_os_page_size();
		uint64_t new_committed_size = (new_offset + page_size - 1) / page_size * page_size;
		if (new_committed_size > arena->reserved_size) {
			new_committed_size = arena->reserved_size;
		}
		uint64_t size_to_commit = new_committed_size - arena->committed_size;
		void* start_addr = arena->base_ptr + arena->committed_size;
		if (!VirtualAlloc(start_addr, size_to_commit, MEM_COMMIT, PAGE_READWRITE)) {
			return NULL;
		}
		arena->committed_size = new_committed_size;
	}

	void* memory = arena->base_ptr + aligned_offset;
	arena->offset = new_offset;
	return memory;
}

void* arena_alloc(Arena *arena, uint64_t size) {
	return arena_alloc_aligned(arena, size, alignof(uint64_t));
}

#define arena_push(arena, T, count) ((T*)arena_alloc_aligned((arena), (uint64_t)count * sizeof(T), alignof(T)))

void arena_reset(Arena* arena) {
	arena->offset = 0;
}

void arena_pop(Arena* arena, uint64_t size) {
	if (arena == NULL || size == 0) return;

	if (size >= arena->offset) {
		size = arena->offset;
	}
	arena->offset -= size;
}

void arena_release(Arena* arena) {
	VirtualFree(arena->base_ptr, 0, MEM_RELEASE);
	free(arena);
}

// Dynamic Array

struct Array {
	void* data;
	uint64_t count;
	uint64_t elem_size;
	uint64_t elem_align;
	uint64_t stride;
	Arena* arena;
};

bool array_init(Array* arr, uint64_t reserve_size, uint64_t elem_size, uint64_t elem_align) {
	if (arr == NULL || reserve_size == 0 || elem_size == 0) return false;
	if (elem_align == 0) elem_align = alignof(uint64_t);

	Arena *arena = arena_create(reserve_size);
	if (arena == NULL) return false;

	arr->data = arena->base_ptr;
	arr->count = 0;
	arr->elem_size = elem_size;
	arr->elem_align = elem_align;
	arr->stride = (elem_size + elem_align - 1) / elem_align * elem_align;
	arr->arena = arena;
	return true;
}

void* array_push(Array* arr, const void *elem) {
	if (arr == NULL || elem == NULL || arr->arena == NULL) return NULL;

	void* slot = arena_alloc_aligned(arr->arena, arr->stride, arr->elem_align);
	if (slot == NULL) return NULL;

	memcpy(slot, elem, arr->elem_size);
	arr->count++;
	return slot;
}

bool array_pop(Array *arr, void *out_elem) {
	if (arr == NULL || arr->arena == NULL || arr->count == 0) return false;

	arr->count--;
	uint8_t *slot = (uint8_t*)arr->data + arr->count * arr->stride;
	if (out_elem != NULL) {
		memcpy(out_elem, slot, arr->elem_size);
	}

	arena_pop(arr->arena, arr->stride);
	return true;
}

void* array_get(Array *arr, uint64_t index) {
	if (arr == NULL || index >= arr->count) return NULL;
	return (uint8_t*)arr->data + index * arr->stride;
}

void array_clear(Array *arr) {
	if (arr == NULL || arr->arena == NULL) return;
	arr->count = 0;
	arena_reset(arr->arena);
}

void array_release(Array *arr) {
	if (arr == NULL) return;
	if (arr->arena != NULL) {
		arena_release(arr->arena);
	}
	arr->data = NULL;
	arr->count = 0;
	arr->elem_size = 0;
	arr->stride = 0;
	arr->arena = NULL;
}

#endif