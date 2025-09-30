#pragma once

#include "common.h"
#include "ThreadCache.h"
#include "PageCache.h"
#include "CentralCache.h"
#include "ObjectPool.h"

static void* ConcurrentAlloc(size_t size)
{
	//��������ڴ棬ֱ���������
	if (size > MAX_BYTES)
	{
		size_t alignSize = SizeClass::RoundUp(size);//����Ӧ����������ڴ�
		size_t kpage = alignSize >> PAGE_SHIFT;//�������ҳ

		PageCache::GetInstance()->_pageMtx.lock();
		Span* span = PageCache::GetInstance()->NewSpan(kpage);
		span->_objSize = size;
		PageCache::GetInstance()->_pageMtx.unlock();

		void* ptr = (void*)(span->_pageId << PAGE_SHIFT);
		return ptr;
	}
	else
	{
		// ͨ��TLS ÿ���߳������Ļ�ȡ�Լ���ר����ThreadCache����
		if (pTLSThreadCache == nullptr)
		{
			//pTLSThreadCache = new ThreadCache;
			static ObjectPool<ThreadCache> tcPool;//ÿ������Ψһ���ڴ��
			pTLSThreadCache = tcPool.New();
		}

		//cout << std::this_thread::get_id() << ":" << pTLSThreadCache << endl;

		return pTLSThreadCache->Allocate(size);
	}
	
}

static void ConcurrentFree(void* ptr)
{
	Span* span = PageCache::GetInstance()->MapObjectToSpan(ptr);//��ȡ��ַ��Ӧ��span
	size_t size = span->_objSize;//��span�л�ȡ��ַ���ڴ��С

	if (size < MAX_BYTES)
	{
		PageCache::GetInstance()->_pageMtx.lock();
		PageCache::GetInstance()->ReleaseSpanToPageCache(span);
		PageCache::GetInstance()->_pageMtx.unlock();
	}
	else
	{
		assert(pTLSThreadCache);
		pTLSThreadCache->Deallocate(ptr, size);
	}

}