#include <rendering/MeshBuffer.hpp>
#include <rendering/GLBufferPool.hpp>
#include <string.h>
#include <vector>
#include <unigl.hpp>

extern "C" {
int gl4es_web_draw_mesh_vao(
	GLuint* ioVao,
	uint8_t* ioVaoMask,
	uint8_t* ioVaoDirty,
	GLuint arrayBuf,
	GLuint elemBuf,
	GLenum drawMode,
	GLsizei elemCount,
	GLenum elemType,
	GLsizei arrayCount,
	uint8_t stride,
	uint8_t posOff,
	uint8_t texOff,
	uint8_t colOff,
	uint8_t normOff
);
void gl4es_web_delete_vao(GLuint vao);
}

namespace {

struct MeshVaoEntry {
	GLuint vao = 0;
	GLuint elemBuf = 0;
	const MeshBuffer::VertexFormat* fmt = nullptr;
	uint8_t mask = 0xFF;
	uint8_t dirty = 1;
};

static std::vector<MeshVaoEntry> s_vaoTable;

static inline MeshVaoEntry& getVaoEntry(GLuint arrayBuf) {
	if(arrayBuf >= s_vaoTable.size()) {
		s_vaoTable.resize(arrayBuf + 64);
	}
	return s_vaoTable[arrayBuf];
}

static inline void invalidateVao(GLuint arrayBuf) {
	if(arrayBuf && arrayBuf < s_vaoTable.size()) {
		s_vaoTable[arrayBuf].dirty = 1;
	}
}

} // namespace

void oldpe_meshbuffer_delete_vao_for_buffer(GLuint arrayBuf) {
	if(arrayBuf && arrayBuf < s_vaoTable.size()) {
		if(s_vaoTable[arrayBuf].vao) {
			gl4es_web_delete_vao(s_vaoTable[arrayBuf].vao);
			s_vaoTable[arrayBuf].vao = 0;
		}
		s_vaoTable[arrayBuf].dirty = 1;
		s_vaoTable[arrayBuf].elemBuf = 0;
		s_vaoTable[arrayBuf].fmt = nullptr;
	}
}

MeshBuffer::MeshBuffer(void) {
	memset((void*)this, 0, sizeof(MeshBuffer));
}

MeshBuffer::MeshBuffer(MeshBuffer&& o) : MeshBuffer() {
	this->_move(o);
}

MeshBuffer::MeshBuffer(const MeshBuffer::VertexFormat* a2, void* a3, int32_t a4, void* a5, uint32_t a6, int32_t a7, uint32_t a8) {
	this->arrayBuffer = 0;
	this->arrayElementsBuffer = 0;
	this->arraysCount = 0;
	this->elementsCount = 0;
	this->drawMode = 0;
	this->transformX = 0;
	this->transformY = 0;
	this->transformZ = 0;
	this->load(a2, a3, a4, a5, a6, a7, a8);
}

bool_t MeshBuffer::_load(const MeshBuffer::VertexFormat* a2, void* a3, int32_t a4, void* a5, uint32_t a6, int32_t a7, uint32_t a8) {
	if(!a3 || a4 <= 2 || !a8 || !a2) return 0;
	this->arraysCount = a4;
	this->drawMode = a8;
	this->elementsCount = a6;
	this->vertexFormat = a2;
	this->drawType = (a7 != 2) ? GL_UNSIGNED_BYTE : GL_UNSIGNED_SHORT;

	int32_t v12 = a2->stride * a4;
	if(!this->arrayBuffer) {
		this->arrayBuffer = glBufferPool.getArray();
		if(this->arrayBuffer == 0) return 0;
	}

	glBindBuffer(GL_ARRAY_BUFFER, this->arrayBuffer);
	glBufferData(GL_ARRAY_BUFFER, v12, a3, GL_STATIC_DRAW);
	if(this->elementsCount && a7 && a5) {
		if(!this->arrayElementsBuffer) {
			this->arrayElementsBuffer = glBufferPool.getElement();
			if(!this->arrayElementsBuffer) return 0;
		}
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, this->arrayElementsBuffer);
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, this->elementsCount * a7, a5, GL_STATIC_DRAW);
	} else {
		if(this->arrayElementsBuffer) glBufferPool.releaseElement(this->arrayElementsBuffer);
		this->arrayElementsBuffer = 0;
	}

	invalidateVao(this->arrayBuffer);
	return 1;
}

void MeshBuffer::_move(MeshBuffer& a2) {
	this->reset();
	this->arrayBuffer = a2.arrayBuffer;
	this->arraysCount = a2.arraysCount;
	this->vertexFormat = a2.vertexFormat;
	this->arrayElementsBuffer = a2.arrayElementsBuffer;
	this->elementsCount = a2.elementsCount;
	this->drawType = a2.drawType;
	this->drawMode = a2.drawMode;
	a2.arrayElementsBuffer = 0;
	a2.arrayBuffer = 0;
	a2.elementsCount = 0;
	a2.arraysCount = 0;
	a2.vertexFormat = 0;
}

MeshBuffer& MeshBuffer::operator=(MeshBuffer&& a2) {
	this->_move(a2);
	return *this;
}

void MeshBuffer::render() {
	if(this->arrayBuffer && this->arraysCount > 3 && this->drawMode && this->vertexFormat) {
		MeshVaoEntry& entry = getVaoEntry(this->arrayBuffer);
		if(entry.elemBuf != this->arrayElementsBuffer || entry.fmt != this->vertexFormat) {
			entry.elemBuf = this->arrayElementsBuffer;
			entry.fmt = this->vertexFormat;
			entry.dirty = 1;
		}
		if(gl4es_web_draw_mesh_vao(
			&entry.vao,
			&entry.mask,
			&entry.dirty,
			this->arrayBuffer,
			this->arrayElementsBuffer,
			this->drawMode,
			this->elementsCount,
			this->drawType,
			this->arraysCount,
			this->vertexFormat->stride,
			this->vertexFormat->offsets[0],
			this->vertexFormat->offsets[1],
			this->vertexFormat->offsets[2],
			this->vertexFormat->offsets[3])) {
			return;
		}
		glBindBuffer(GL_ARRAY_BUFFER, this->arrayBuffer);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, this->arrayElementsBuffer);
		this->vertexFormat->bindArrays();
		if(this->elementsCount) {
			glDrawElements(this->drawMode, this->elementsCount, this->drawType, 0);
		} else {
			glDrawArrays(this->drawMode, 0, this->arraysCount);
		}
	}
}

bool_t MeshBuffer::load(const MeshBuffer::VertexFormat* a2, void* a3, int32_t a4, void* a5, uint32_t a6, int32_t a7, uint32_t a8) {
	if(this->_load(a2, a3, a4, a5, a6, a7, a8)) {
		return 1;
	}
	this->reset();
	return 0;
}

void MeshBuffer::reset() {
	if(this->arrayBuffer) {
		invalidateVao(this->arrayBuffer);
		glBufferPool.releaseArray(this->arrayBuffer);
	}
	if(this->arrayElementsBuffer) glBufferPool.releaseElement(this->arrayElementsBuffer);

	this->arrayBuffer = 0;
	this->arraysCount = 0;
	this->arrayElementsBuffer = 0;
	this->elementsCount = 0;
	this->drawMode = 0;
	this->drawType = 0;
	this->vertexFormat = 0;
}

MeshBuffer::~MeshBuffer() {
	this->reset();
}

void MeshBuffer::VertexFormat::bindArrays() const {
	glVertexPointer(3, GL_FLOAT, this->stride, (void*)(uintptr_t)this->offsets[0]);
	uint8_t texOffset = this->offsets[1];
	if(texOffset != 255) glTexCoordPointer(2, GL_FLOAT, this->stride, (void*)(uintptr_t)texOffset);
	uint8_t colOffset = this->offsets[2];
	if(colOffset != 255) glColorPointer(4, GL_UNSIGNED_BYTE, this->stride, (void*)(uintptr_t)colOffset);
	uint8_t normOffset = this->offsets[3];
	if(normOffset != 255) glNormalPointer(GL_BYTE, this->stride, (void*)(uintptr_t)normOffset);
}
