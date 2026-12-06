// Single-threaded WebAssembly stubs for libcurl, pthreads/CThread, ThreadCollection, and CommandServer.
#include <network/mco/CurlRestRequestJob.hpp>
#include <network/CommandServer.hpp>
#include <network/ConnectedClient.hpp>
#include <util/CThread.hpp>
#include <util/ThreadCollection.hpp>
#include <util/Job.hpp>
#include <stdio.h>

// ---- CurlRestRequestJob (disabled in browser; legacy Mojang Realms API is dead) ----
CurlRestRequestJob::CurlRestRequestJob() {
	this->field_58 = 0;
	this->field_5C = 0;
	this->httpStatusOrNegativeError = -1;
	this->started = false;
}

bool CurlRestRequestJob::isRunning() {
	return false;
}

void CurlRestRequestJob::onRequestComplete(int, int status, const std::string& body) {
	this->httpStatusOrNegativeError = status;
	this->content = body;
}

CurlRestRequestJob::~CurlRestRequestJob() {
}

void CurlRestRequestJob::stop() {
	this->trySetStatus(JS_STOPPED);
	this->started = false;
}

void CurlRestRequestJob::run() {
	this->trySetStatus(JS_FINISHED);
}

void CurlRestRequestJob::finish() {
}

// ---- CThread (runs synchronously on single-threaded Wasm; zero SharedArrayBuffer requirement) ----
CThread::CThread(void* (*func)(void*), void* args) {
	this->function = func;
	if(func) {
		func(args);
	}
}

int32_t CThread::sleep(uint32_t) {
	return 0;
}

int32_t CThread::join() {
	return 0;
}

CThread::~CThread() {
}

// ---- ThreadCollection (single-threaded queue; no std::thread spawned) ----
ThreadCollection::ThreadCollection(uint32_t) {
	this->isStopped = false;
}

ThreadCollection::~ThreadCollection() {
	this->isStopped = true;
}

void ThreadCollection::enqueue(std::shared_ptr<Job> job) {
	if(job) {
		job->trySetStatus(JS_STOPPED);
	}
}

void ThreadCollection::processUIThread() {
	while(!this->field_34.empty()) {
		auto it = this->field_34.front();
		if(it && it->status == JS_FINISHED) {
			it->finish();
		}
		this->field_34.pop_front();
	}
}

// ---- CommandServer (Pi Edition TCP command API; disabled in browser) ----
std::string CommandServer::Ok = "Ok";
std::string CommandServer::Fail = "Fail";

CommandServer::CommandServer(Minecraft* mc) {
	this->initialized = 0;
	this->_socket = -1;
	this->minecraft = mc;
	this->checkpoint = 0;
	this->camera = 0;
}

CommandServer::~CommandServer() {
}

void CommandServer::_close() {
}

void CommandServer::_updateAccept() {
}

bool CommandServer::_updateClient(ConnectedClient&) {
	return false;
}

void CommandServer::_updateClients() {
}

void CommandServer::dispatchPacket(Packet&) {
}

bool CommandServer::handleCheckpoint(bool) {
	return false;
}

std::string CommandServer::handleEventPollMessage(ConnectedClient&, const std::string&) {
	return "";
}

std::string CommandServer::handleSetSetting(const std::string&, int32_t) {
	return CommandServer::Fail;
}

bool CommandServer::init(int16_t) {
	return false;
}

std::string CommandServer::parse(ConnectedClient&, const std::string&) {
	return CommandServer::Fail;
}

void CommandServer::tick() {
}
