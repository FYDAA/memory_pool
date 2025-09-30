#include "ThreadCache.h"
#include "CentralCache.h"

//向central cache申请index桶下的size大小的内存
void* ThreadCache::FetchFromCentralCache(size_t index, size_t size)
{
	// 慢开始反馈调节算法
	// 1、最开始不会一次向central cache一次批量要太多，因为要太多了可能用不完
	// 2、如果你不断要这个size大小内存需求，那么batchNum就会不断增长，直到上限
	// 3、size越大，一次向central cache要的batchNum就越小
	// 4、size越小，一次向central cache要的batchNum就越大
	size_t batchNum = min(_freeLists[index].MaxSize(), SizeClass::NumMoveSize(size));

	if (_freeLists[index].MaxSize() == batchNum)
	{
		_freeLists[index].MaxSize() += 1;
	}

	void* start = nullptr;
	void* end = nullptr;
	//batchNum是希望获得多少个size，根据这个去Central cache获取一段用start和end标记的连续空间
	size_t actualNum = CentralCache::GetInstance()->FetchRangeObj(start, end, batchNum, size);
	//actualNum是实际获得了多少个
	assert(actualNum > 0);

	if (actualNum == 1)//如果只获得一个，直接返回使用
	{
		assert(start == end);
		return start;
	}
	else               //获得了多个把第一个返回使用,后面的插入到对应的index的这个桶里
	{
		_freeLists[index].PushRange(NextObj(start), end, actualNum - 1);
		return start;
	}
	return nullptr;
}

//线程申请内存
void* ThreadCache::Allocate(size_t size)
{
	assert(size <= MAX_BYTES);//不超过最大内存
	size_t alignSize = SizeClass::RoundUp(size);//算出申请多大的内存
	size_t index = SizeClass::Index(size);//算出对应哪个的桶

	if (!_freeLists[index].Empty())//看线程的这个桶下有没有空闲的，有直接弹出使用
	{
		return _freeLists[index].pop();
	}
	else
	{
		return FetchFromCentralCache(index, alignSize);//没有向central cache申请index桶下的alignsize大小的内存
	}
}

//释放大小为size的ptr对象
void ThreadCache::Deallocate(void* ptr, size_t size)
{
	assert(ptr);
	assert(size <= MAX_BYTES);

	//找对应的链表桶，插入对象
	size_t index = SizeClass::Index(size);
	_freeLists[index].push(ptr);

	//检查当前链表桶的长度是不是过大，过大要还给central cache
	if (_freeLists[index].Size() >= _freeLists[index].MaxSize())
	{
		ListTooLong(_freeLists[index], size);
	}
}

void ThreadCache::ListTooLong(FreeList& list, size_t size)
{
	void* start = nullptr;
	void* end = nullptr;
	list.PopRange(start, end, list.MaxSize());//在这个桶下，弹出maxsize个内存,还给central cache

	CentralCache::GetInstance()->ReleaseListToSpan(start, size);//获取唯一的central cache，然后把这段内存还给central cache,不用传end，因为这段内存已经切下来了
}