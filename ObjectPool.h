#pragma once

#include "common.h"


using std::cout;
using std::endl;

//用定长N
//template<size_t N>
//class ObjectPool
//{}

//用特定的模板T，也是固定大小
template<class T>
class ObjectPool
{
public:
	T* New()
	{
		T* ret = nullptr;
		if (_freeList)//如果有还回来的，直接用
		{
			void* next = *((void**)_freeList);
			ret = (T*)_freeList;
			_freeList = next;
		}
		else
		{
			//如果剩余字节不够一个对象的大小，重新开辟
			if (_remainBytes < sizeof(T))
			{
				_remainBytes = 128 * 1024;
				_memory = (char*)SystemAlloc(_remainBytes >> 13);

				if (_memory == nullptr)
					throw std::bad_alloc();
			}

			ret = (T*)_memory;
			size_t retSize = sizeof(T) < sizeof(void*) ? sizeof(void*) : sizeof(T);//保证最小内存够保存一个指针的
			_memory += retSize;
			_remainBytes -= retSize;

		}

		//使用定位new，分配完空间显示的调用构造函数
		new(ret)T;
		return ret;
	}


	void Delete(T* obj)
	{
		//显示调用析构
		obj->~T();

		//用头插，把用完还回来的空间插入_freeList
		*(void**)obj = _freeList;
		_freeList = obj;
	}



private:
	char* _memory = nullptr;//指向申请的大块内存
	size_t _remainBytes = 0;//大块内存被切分后，剩余的字节
	void* _freeList = nullptr;//被释放后，还回来的内存链接
};