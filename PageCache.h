#pragma once
#include "common.h"
#include "ObjectPool.h"

class PageCache
{
public:
	static PageCache* GetInstance()//获取唯一的pagecache
	{
		return &_sInst;
	}

	//获得这个obj对应那个span
	Span* MapObjectToSpan(void* obj);

	//把完整的空闲span还给pagecache，并且在pagecache合并
	void ReleaseSpanToPageCache(Span* span);

	//获取一个k页的span
	Span* NewSpan(size_t k);

	std::mutex _pageMtx;//锁
private:
	SpanList _spanLists[NPAGES];//pagecache也是桶，但是是直接映射，1位置对应的是大小为1的页，2位置对应的是大小为2的页

	ObjectPool<Span> _spanPool;//用定长内存池来申请span，替代new

	std::unordered_map<PAGE_ID, Span*> _idSpanMap;//存储每个页号对应的span，便于查找

	//禁用构造保持只有一个pagecache
	PageCache()
	{}
	PageCache(const PageCache&) = delete;

	static PageCache _sInst;
};
