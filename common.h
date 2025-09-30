#pragma once

#include <iostream>
#include <vector>
#include <time.h>
#include <assert.h>
#include <thread>
#include <mutex>
#include <algorithm>
#include <Windows.h>
#include <unordered_map>
#include <map>
#include <atomic>
using std::cout;
using std::endl;

static const size_t MAX_BYTES = 256 * 1024;//可以申请的最大内存
static const size_t NFREELIST = 208;//自由链表桶的数量
static const size_t NPAGES = 129;//Page Cache 支持的最大连续页数
static const size_t PAGE_SHIFT = 13;//一页的内存容量 13 为8k


#ifdef _WIN64
typedef unsigned long long PAGE_ID;
#elif _WIN32
typedef size_t PAGE_ID;
#else
//
#endif


//堆上申请空间
inline static void* SystemAlloc(size_t kpage)
{
#ifdef _WIN32
	void* ptr = VirtualAlloc(0, kpage << 13, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
#else
	// linux下brk mmap等
#endif

	if (ptr == nullptr)
		throw std::bad_alloc();

	return ptr;
}

//堆上释放空间
inline static void SystemFree(void* ptr)
{
#ifdef _WIN32
	VirtualFree(ptr, 0, MEM_RELEASE);
#else
	//
#endif
}

static void*& NextObj(void* obj)//取出一个内存的头4/8字节，可以用这个来链接下一个内存地址
{
	return *(void**)obj;
}

//自由链表
class FreeList
{
public:
	void push(void* obj)//插入一个内存
	{
		assert(obj);

		//头插
		NextObj(obj) = _freeList;//头插
		_freeList = obj;

		++_size;
	}

	void PushRange(void* start, void* end, size_t n)//插入一个区间的内存,n为插入个数
	{
		NextObj(end) = _freeList;//头插
		_freeList = start;

		_size += n;
	}

	void* pop()//弹出一个内存
	{
		assert(_freeList);

		void* obj = _freeList;//让第一个地址等于obj
		_freeList = NextObj(obj);//取出obj，让头指针指向obj的下一位

		--_size;

		return obj;
	}

	void PopRange(void*& start, void*& end, size_t n)//弹出一段内存，n为个数
	{
		assert(n <= _size);
		start = _freeList;
		end = start;

		for (size_t i = 0; i < n - 1; ++i)//找到长度为n的end
		{
			end = NextObj(end);
		}

		_freeList = NextObj(end);
		NextObj(end) = nullptr;//将这一段内存取下

		_size -= n;
	}

	bool Empty()
	{
		return _freeList == nullptr;
	}

	size_t& MaxSize()
	{
		return _maxSize;
	}

	size_t Size()
	{
		return _size;
	}
private:
	void* _freeList = nullptr;//自由链表的指针
	size_t _maxSize = 1;//表示每次申请最多的个数
	size_t _size = 0;//表示一个链表中当前有几个内存对象
};

//对齐规则
class SizeClass
{
public:
	// 整体控制在最多10%左右的内碎片浪费
	// [1,128]					8byte对齐	    freelist[0,16)
	// [128+1,1024]				16byte对齐	    freelist[16,72)
	// [1024+1,8*1024]			128byte对齐	    freelist[72,128)
	// [8*1024+1,64*1024]		1024byte对齐     freelist[128,184)
	// [64*1024+1,256*1024]		8*1024byte对齐   freelist[184,208)

	/*size_t _RoundUp(size_t size, size_t alignNum)
	{
		size_t alignSize;
		if (size % alignNum != 0)
		{
			alignSize = (size / alignNum + 1)*alignNum;
		}
		else
		{
			alignSize = size;
		}

		return alignSize;
	}*/
	// 1-8 

	static inline size_t _RoundUp(size_t bytes, size_t alignNum)
	{
		return ((bytes + alignNum - 1) & ~(alignNum - 1));
	}

	static inline size_t RoundUp(size_t size)
	{
		if (size <= 128)
		{
			return _RoundUp(size, 8);
		}
		else if (size <= 1024)
		{
			return _RoundUp(size, 16);
		}
		else if (size <= 8 * 1024)
		{
			return _RoundUp(size, 128);
		}
		else if (size <= 64 * 1024)
		{
			return _RoundUp(size, 1024);
		}
		else if (size <= 256 * 1024)
		{
			return _RoundUp(size, 8 * 1024);
		}
		else
		{
			return _RoundUp(size, 1 << PAGE_SHIFT);
		}
	}



	/*size_t _Index(size_t bytes, size_t alignNum)
	{
		if (bytes % alignNum == 0)
		{
			return bytes / alignNum - 1;
		}
		else
		{
			return bytes / alignNum;
		}
	}*/

	static inline size_t _Index(size_t bytes, size_t align_shift)
	{
		return ((bytes + (1 << align_shift) - 1) >> align_shift) - 1;
	}

	// 计算映射的哪一个自由链表桶
	static inline size_t Index(size_t bytes)
	{
		assert(bytes <= MAX_BYTES);

		// 每个区间有多少个链
		static int group_array[4] = { 16, 56, 56, 56 };
		if (bytes <= 128) {
			return _Index(bytes, 3);
		}
		else if (bytes <= 1024) {
			return _Index(bytes - 128, 4) + group_array[0];
		}
		else if (bytes <= 8 * 1024) {
			return _Index(bytes - 1024, 7) + group_array[1] + group_array[0];
		}
		else if (bytes <= 64 * 1024) {
			return _Index(bytes - 8 * 1024, 10) + group_array[2] + group_array[1] + group_array[0];
		}
		else if (bytes <= 256 * 1024) {
			return _Index(bytes - 64 * 1024, 13) + group_array[3] + group_array[2] + group_array[1] + group_array[0];
		}
		else {
			assert(false);
		}

		return -1;
	}


	//thread cache一次从central cache获取多少个
	static size_t NumMoveSize(size_t size)
	{
		assert(size > 0);

		//小对象获得多，大对象获得少
		int num = MAX_BYTES / size;
		if (num < 2)
			num = 2;
		if (num > 512)
			num = 512;

		return num;
	}

	//计算一次申请几页的内存
	static size_t NumMovePage(size_t size)
	{
		size_t num = NumMoveSize(size);//先计算获得多少个size
		size_t npage = num * size;//根据获得多少个，算出一共多少字节

		npage >>= PAGE_SHIFT;//算出这些字节对应多少页
		if (npage == 0)
			npage = 1;//最少给1页

		return npage;
	}

};

//span节点
struct Span
{
	PAGE_ID _pageId = 0; //大块内存的起始页页号
	size_t _n = 0;//页的数量

	Span* _next = nullptr;
	Span* _prev = nullptr;//双向链表结构

	size_t _objSize = 0;//小块内存的大小
	size_t _useCount = 0;//切好的小块内存，分配给thread cache的数量
	void* _freeList = nullptr;//切好的小块内存的自由链表

	bool _isUse = false;//判断当前span是否正在被使用
};

//span的带头双循环链表
class SpanList
{
public:
	SpanList()
	{
		_head = new Span;
		_head->_next = _head;
		_head->_prev = _head;
	}

	Span* Begin()
	{
		return _head->_next;
	}


	Span* End()
	{
		return _head;
	}

	bool Empty()
	{
		return _head->_next == _head;
	}

	void PushFront(Span* span)//头插一个span
	{
		Insert(Begin(), span);
	}

	void Insert(Span* pos, Span* newSpan)
	{
		assert(pos && newSpan);

		Span* prev = pos->_prev;
		prev->_next = newSpan;
		newSpan->_prev = prev;
		newSpan->_next = pos;
		pos->_prev = newSpan;
	}

	Span* PopFront()//弹出第一个span
	{
		Span* front = _head->_next;
		Erase(front);
		return front;
	}

	void Erase(Span* pos)//弹出指定的span
	{
		assert(pos && pos != _head);

		Span* prev = pos->_prev;
		Span* next = pos->_next;

		prev->_next = next;
		next->_prev = prev;
	}

private:
	Span* _head;//头节点
public:
	std::mutex _mtx;//桶锁
};

