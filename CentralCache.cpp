#include "CentralCache.h"
#include "PageCache.h"

CentralCache CentralCache::_sInst;

// 在list这个链中获取一个非空的span
Span* CentralCache::GetOneSpan(SpanList& list, size_t size)
{
	Span* it = list.Begin();//首先看这个链表中有没有可用的span
	while (it != list.End())
	{
		if (it->_freeList != nullptr)//如果这个span还有空余内存，就返回这个span
			return it;
		else
			it = it->_next;
	}

	//当前central cache这个桶里没有可用span了，需要向pagecache 申请
	list._mtx.unlock();//解central cache锁 这样其他线程可以进行释放了

	PageCache::GetInstance()->_pageMtx.lock();//pagecache上锁
	Span* span = PageCache::GetInstance()->NewSpan(SizeClass::NumMovePage(size));//从pagecache获得一个足够页数的内存
	span->_isUse = true;
	span->_objSize = size;
	PageCache::GetInstance()->_pageMtx.unlock();//pagecache解锁

	//计算span的自由链表的起始地址和页数
	char* start = (char*)(span->_pageId << PAGE_SHIFT); //span的页号就是自由链表的起始地址除每页的大小
	size_t bytes = span->_n << PAGE_SHIFT;              //计算这些页一共多少字节
	char* end = start + bytes;                          //起始地址加上字节就是结束地址

	//把申请到的span中的自由链表进行链接
	//先让第一块做头，后面尾插，让start到end这一段区域，每个size大小的内存，前4/8个字节保存下一块内存的地址
	span->_freeList = start;
	start += size;
	void* tail = span->_freeList;
	while (start < end)
	{
		NextObj(tail) = start;
		tail = NextObj(tail);
		start += size;
	}
	NextObj(tail) = nullptr;

	//span的自由链表已经切好，挂回到central cache的桶里，加锁
	list._mtx.lock();
	list.PushFront(span);

	return span;
}

// 从中心缓存获取一定数量的对象给thread cache
size_t CentralCache::FetchRangeObj(void*& start, void*& end, size_t batchNum, size_t size)
{
	size_t index = SizeClass::Index(size);//计算映射到哪一个桶
	_spanLists[index]._mtx.lock();//在这个central cache桶上锁

	Span* span = GetOneSpan(_spanLists[index], size);//在这个桶里获得一个可用的span
	assert(span);
	assert(span->_freeList);

	// 从span中获取batchNum个对象
	// 如果不够batchNum个，有多少拿多少
	start = span->_freeList;
	end = start;
	size_t i = 0;
	size_t actualNum = 1;//真能获得的个数
	while (i < batchNum - 1 && NextObj(end) != nullptr)
	{
		end = NextObj(end);
		++i;
		++actualNum;
	}
	span->_freeList = NextObj(end);//把start到end这一段从central cache的span的freelist中切除
	NextObj(end) = nullptr;
	span->_useCount += actualNum;

	_spanLists[index]._mtx.unlock();//任务完成，解锁

	return actualNum;//返回实际拿到的个数
}

//将以start为起始的这一段内存，还给对应的span
void CentralCache::ReleaseListToSpan(void* start, size_t size)
{
	size_t index = SizeClass::Index(size);//计算映射到那个桶
	_spanLists[index]._mtx.lock();//给这个桶先上锁

	while (start)
	{
		//一个个处理，先处理start，把start的下一个存储下来，存到next中
		void* next = NextObj(start);

		Span* span = PageCache::GetInstance()->MapObjectToSpan(start);//获得start对应的是那个span
		NextObj(start) = span->_freeList;//把start头插到对应的span
		span->_freeList = start;
		span->_useCount--;//span还回来一个所以，usecount--

		//等于0说明span的所有对象都还回来了，是完整的，可以还给pagecache了
		if (span->_useCount == 0)
		{
			//把这个span从central cache移除
			_spanLists[index].Erase(span);

			//
			span->_freeList = nullptr;
			span->_next = nullptr;
			span->_prev = nullptr;

			_spanLists[index]._mtx.unlock();

			PageCache::GetInstance()->_pageMtx.lock();
			PageCache::GetInstance()->ReleaseSpanToPageCache(span);//把这个span还给pagecache，并看能否合并
			PageCache::GetInstance()->_pageMtx.unlock();

			_spanLists[index]._mtx.lock();
		}

		start = next;//处理完start了，继续处理下一个
	}

	_spanLists[index]._mtx.lock();//解锁

}