
typedef unsigned int u32;
typedef int i32;


extern void *malloc(u32 size);
extern void *memcpy(void *destination, const void *source, u32 size);
extern void *memmove(void *destination, const void *source, u32 size);
extern int printf(const char *format, ...);
extern int scanf(const char *format, ...);

/*
  Vec<T> 的运行时结构体
  data 是当前vec的起始地址，占4字节；
  len 是vec长度，占4字节；
  cap 是vec容量，占用4字节
 */
typedef struct {
    void *data;
    u32 len;
    u32 cap;
} RxVec;

// 统一的堆内存分配接口：__rx_alloc(size, align)
void *__rx_alloc(u32 size, u32 align) {
    (void)align;
    return malloc(size);
}

// 创建空 Vec时只申请12字节的 Header即可

void *__rx_vec_new(u32 element_size, u32 element_align) {
    (void)element_size;
    (void)element_align;

    RxVec *vec = (RxVec *)__rx_alloc((u32)sizeof(RxVec), 4);
    vec->data = (void *)0;
    vec->len = 0;
    vec->cap = 0;
    return vec;
}

/*
  在 Vec 末尾插入一个元素
  handle 指向 Vec Header,element 指向待插入元素的字节数据。
 
  处理顺序:
   1. 如果 len == cap，说明空间已满，需要翻倍处理
   2. 申请新缓冲区，并把已有元素的字节复制过去，为了方便，旧缓冲区没有释放
   3. 把新元素复制到 data + len * element_size
   4. len 加一
 */
void __rx_vec_push(void *handle, const void *element, u32 element_size, u32 element_align) {
    RxVec *vec = (RxVec *)handle;

    if (vec->len == vec->cap) {
        u32 new_cap = vec->cap == 0 ? 4 : vec->cap * 2;
        void *new_data = __rx_alloc(new_cap * element_size, element_align);

        if (vec->len != 0) {
            memcpy(new_data, vec->data, vec->len * element_size);
        }

        // 切换到新缓冲区，同时记录扩容后的容量
        vec->data = new_data;
        vec->cap = new_cap;
    }

    char *destination = (char *)vec->data + vec->len * element_size;
    memcpy(destination, element, element_size);
    vec->len += 1;
}

/*
  移除下标 index 对应的元素，并将其写入 output。
 
  处理顺序：
   1. 找到操作元素的地址 data + index * element_size
   2. 将被移除元素的字节保存到 output，供 Generator 取得返回值
   3. 将它后面的元素整体向左移动一个元素的位置；
   4. 将len 减一
 */
void __rx_vec_remove(void *handle, u32 index, void *output, u32 element_size) {
    RxVec *vec = (RxVec *)handle;
    char *data = (char *)vec->data;
    char *removed = data + index * element_size;

    memcpy(output, removed, element_size);

    u32 following = vec->len - index - 1;
    if (following != 0) {
        memmove(removed, removed + element_size, following * element_size);
    }
    vec->len -= 1;
}

// Rx 的三个整数输入输出内置函数。
  
i32 get_i32(void) {
    i32 value;
    (void)scanf("%d", &value);
    return value;
}

void print_i32(i32 value) {
    (void)printf("%d", value);
}

void println_i32(i32 value) {
    (void)printf("%d\n", value);
}
