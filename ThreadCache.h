#pragma once

#include"common.h"

class ThreadCache
{
public:
	//申请释放内存
	void* Allocate(size_t size);
	void Deallocate(void* ptr, size_t size);

	//从上一层，中心缓存获取内存
	void* FetchFromCentralCache(size_t index, size_t size);

	//链表过长时，会受到central cache
	void ListTooLong(FreeList& list, size_t size);

private:
	FreeList _freeLists[NFREELIST];//自由链表数组
};

//用tls存储线程对象
static _declspec(thread) ThreadCache* pTLSThreadCache = nullptr;