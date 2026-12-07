# day 3 测试

---

我们现在进行功能测试的内容：

- 操作1：
    插入Key-value 对，其中，
    - Key：int类型，1，2，3，..., 3000
    - Value：std::string类型，均为"aaa...axxxx"（长度固定为2044的字符串,前面2044是字母a，后面四个位是key，比如0001.0013.0198.1234）

- 检查点1：
    利用memTable Iterator去做scan：
    - immutableMemtables[0] 的 key范围是1025~2048
    - immutableMemtables[1] 的 key范围是1~1024
    - mutableMemTable 的 key范围是2049~3000

- 操作2：
    delete 所有 key 是 10倍数的 key-value 对。然后再插入以下键值对
    - Key：int类型，100的倍数，100，200，300，...,3000
    - Value: std::string类型，均为"Testxxxx"（长度固定为8的字符串,后面四个位是key）
    然后，利用mergeIterator进行合并。

- 检查点2：
    mergeIterator 合并出来的结果应该是：
    - key为10倍数但是不是100倍数的均为tombstone
    - key为100倍数的值是"Testxxxx"

- 操作3：
    利用lsmIterator目前的版本，去过滤tombstone。

- 检查点3：
    结果应该是：
    - key为100倍数的值是"Testxxxx"
    - key为10倍数但是不是100倍数的均为不存在
    - 其他是"aaa...axxxx"字符串

- 操作4：
    回收上述所有迭代器，但是保持现有的3个memTable，直接调用lsmStorage的Scan接口

- 检查点4：
    结果应该是：
    - key为100倍数的值是"Testxxxx"
    - key为10倍数但是不是100倍数的均为不存在
    - 其他是"aaa...axxxx"字符串


风格测试、RAII测试、内存安全测试和死锁+线程测试仿照其他案例进行。