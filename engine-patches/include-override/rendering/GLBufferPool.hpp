#pragma once
#include <_types.h>
#include <unordered_set>
#include <queue>
#include <vector>
#include <unigl.hpp>

extern struct GLBufferPool glBufferPool;
extern void oldpe_meshbuffer_delete_vao_for_buffer(GLuint arrayBuf);

// WebGL forbids reusing a GL_ARRAY_BUFFER as GL_ELEMENT_ARRAY_BUFFER (and vice versa).
// Keep two target-segregated pools so chunk rebuilds recycle GPU buffers with zero churn.
struct GLBufferPool {
	std::unordered_set<uint32_t> usedBuffers;
	std::queue<uint32_t> unusedBuffers;
	std::vector<uint32_t> freeArrayBuffers;
	std::vector<uint32_t> freeElementBuffers;
	int reserveCnt;

	static constexpr size_t MAX_POOLED_PER_TARGET = 512;

	GLBufferPool(unsigned int reserveCnt) {
		this->reserveCnt = reserveCnt;
	}

	GLuint getArray() {
		if(!freeArrayBuffers.empty()) {
			GLuint bf = freeArrayBuffers.back();
			freeArrayBuffers.pop_back();
			return bf;
		}
		GLuint bf = 0;
		glGenBuffers(1, &bf);
		return bf;
	}

	void releaseArray(uint32_t n) {
		if(!n) return;
		if(freeArrayBuffers.size() < MAX_POOLED_PER_TARGET) {
			freeArrayBuffers.push_back(n);
		} else {
			oldpe_meshbuffer_delete_vao_for_buffer(n);
			glDeleteBuffers(1, &n);
		}
	}

	GLuint getElement() {
		if(!freeElementBuffers.empty()) {
			GLuint bf = freeElementBuffers.back();
			freeElementBuffers.pop_back();
			return bf;
		}
		GLuint bf = 0;
		glGenBuffers(1, &bf);
		return bf;
	}

	void releaseElement(uint32_t n) {
		if(!n) return;
		if(freeElementBuffers.size() < MAX_POOLED_PER_TARGET) {
			freeElementBuffers.push_back(n);
		} else {
			glDeleteBuffers(1, &n);
		}
	}

	GLuint get() {
		GLuint bf = 0;
		glGenBuffers(1, &bf);
		if(bf) {
			this->usedBuffers.insert(bf);
		}
		return bf;
	}

	void release(uint32_t n) {
		if(!n) return;
		glDeleteBuffers(1, &n);
		this->usedBuffers.erase(n);
	}

	bool_t trim(void) {
		if(!freeArrayBuffers.empty()) {
			glDeleteBuffers((GLsizei)freeArrayBuffers.size(), freeArrayBuffers.data());
			freeArrayBuffers.clear();
		}
		if(!freeElementBuffers.empty()) {
			glDeleteBuffers((GLsizei)freeElementBuffers.size(), freeElementBuffers.data());
			freeElementBuffers.clear();
		}
		return 0;
	}

	~GLBufferPool() {
		this->trim();
	}
};
