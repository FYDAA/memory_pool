#include "PageCache.h"

PageCache PageCache::_sInst;

Span* PageCache::NewSpan(size_t k)
{
	assert(k > 0);

	//申请的大于128页，直接找堆
	if (k > NPAGES - 1)
	{
		void* ptr = SystemAlloc(k);
		Span* span = _spanPool.New();//用我们的定长内存池申请span

		span->_pageId = (PAGE_ID)ptr >> PAGE_SHIFT;
		span->_n = k;

		_idSpanMap[span->_pageId] = span;
		return span;
	}

	//先看pagecache的k桶里有没有空的，有就返回
	if (!_spanLists[k].Empty())
	{
		Span* kSpan = _spanLists[k].PopFront();
		//把每一页都建立好对应关系,方便后续回收
		for (PAGE_ID i = 0; i < kSpan->_n; ++i)
		{
			_idSpanMap[kSpan->_pageId + i] = kSpan;
		}
		return kSpan;
	}

	//到这里说明k桶没有，看k+1到最后的桶有没有，大页可以切成小页
	for (size_t i = k + 1; i < NPAGES; ++i)
	{
		if (!_spanLists[i].Empty())//这个大桶有，切成小的
		{
			Span* nSpan = _spanLists[i].PopFront();//把这个大桶中的Span拿下来
			Span* kSpan = _spanPool.New();

			//把大桶中的大页span切k页下来
			kSpan->_pageId = nSpan->_pageId;
			kSpan->_n = k;

			nSpan->_pageId += k;
			nSpan->_n -= k;

			//把切下来的另一部分插入到小桶
			_spanLists[nSpan->_n].PushFront(nSpan);
			//建立映射关系
			_idSpanMap[nSpan->_pageId] = nSpan;
			_idSpanMap[nSpan->_pageId + nSpan->_n - 1] = nSpan;


			for (PAGE_ID i = 0; i < kSpan->_n; ++i)
			{
				_idSpanMap[kSpan->_pageId + i] = kSpan;
			}

			return kSpan;
		}
	}


	//到这里说明后面没有空的span，就需要向堆申请
	Span* bigSpan = new Span;
	void* ptr = SystemAlloc(NPAGES - 1);//申请128页的内存
	bigSpan->_pageId = (PAGE_ID)ptr >> PAGE_SHIFT;//起始地址除每页的内存大小就是页号
	bigSpan->_n = NPAGES - 1;//128页

	_spanLists[bigSpan->_n].PushFront(bigSpan);//插入pagecache的128桶

	return NewSpan(k);//递归调用自己，把新申请的128进行切分，切分后就会返回，不会再回到这里申请
}

//获得obj这个对象对应的span
Span* PageCache::MapObjectToSpan(void* obj)
{
	PAGE_ID id = ((PAGE_ID)obj >> PAGE_SHIFT);//这段空间的起始地址除每页的内存大小就是这个span的页号id
	std::unique_lock<std::mutex> lock(_pageMtx);
	auto ret = _idSpanMap.find(id);           //查找这个id对应的span

	if (ret != _idSpanMap.end())
	{
		return ret->second;//能找到返回对应的span
	}
	else
	{
		assert(false);
		return nullptr;
	}
}


//把完整的span还给pagecache，并且看能不能合并
void PageCache::ReleaseSpanToPageCache(Span* span)
{
	//大于128页的直接还给堆
	if (span->_n > NPAGES - 1)
	{
		void* ptr = (void*)(span->_pageId << PAGE_SHIFT);//算出起始地址
		SystemFree(ptr);

		_spanPool.Delete(span);

		return;
	}

	//向前合并
	while (1)
	{
		PAGE_ID prevId = span->_pageId - 1;//看这个span的前一页有没有

		auto ret = _idSpanMap.find(prevId);//找前一页
		if (ret == _idSpanMap.end())
		{
			break;
		}

		//有前一页，但是在使用,不合并
		Span* prevSpan = ret->second;
		if (prevSpan->_isUse == true)
		{
			break;
		}

		//到这里说明没有使用，合并
		//超过128，最大页，不合并
		if (prevSpan->_n + span->_n > NPAGES - 1)
		{
			break;
		}

		span->_pageId = prevSpan->_pageId;
		span->_n += prevSpan->_n;

		_spanLists[prevSpan->_n].Erase(prevSpan);
		_spanPool.Delete(prevSpan);
	}

	// 向后合并
	while (1)
	{
		PAGE_ID nextId = span->_pageId + span->_n;
		auto ret = _idSpanMap.find(nextId);
		if (ret == _idSpanMap.end())
		{
			break;
		}

		Span* nextSpan = ret->second;
		if (nextSpan->_isUse == true)
		{
			break;
		}

		if (nextSpan->_n + span->_n > NPAGES - 1)
		{
			break;
		}

		span->_n += nextSpan->_n;

		_spanLists[nextSpan->_n].Erase(nextSpan);
		_spanPool.Delete(nextSpan);
	}

	_spanLists[span->_n].PushFront(span);
	span->_isUse = false;
	_idSpanMap[span->_pageId] = span;
	_idSpanMap[span->_pageId + span->_n - 1] = span;
}