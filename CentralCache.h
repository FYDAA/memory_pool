#pragma once

#include"common.h"

//单例，只有一个
class CentralCache
{
public:
	static CentralCache* GetInstance()//获得唯一的一个central cache
	{
		return &_sInst;
	}

	// 获取一个非空的span
	Span* GetOneSpan(SpanList& list, size_t byte_size);

	// 从中心缓存获取一定数量的对象给thread cache
	size_t FetchRangeObj(void*& start, void*& end, size_t batchNum, size_t size);

	//将一定数量的对象还给对应的span
	void ReleaseListToSpan(void* start, size_t byte_size);

private:
	SpanList _spanLists[NFREELIST];//central cache 也是208个桶，不过每个保存的是span的带头双循环链表

private:
	CentralCache(){}//把构造都禁用掉，保持只有一个

	CentralCache(const CentralCache&) = delete;

	static CentralCache _sInst;//只实例化一个central cache 
};
