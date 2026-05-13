本项目是 kvstore-finish，一个 C/C++ KV 存储服务器项目。

长期原则：
1. 保持现有功能行为不变。
2. 小步重构，每步保证 make 通过。
3. 不要删除 Reactor / Proactor / NtyCo。
4. 不要把项目描述成只有 Reactor。
5. 网络后端只负责网络 I/O，不直接操作具体存储引擎。
6. client/ 放客户端代码。
7. test/ 放测试程序。
8. test/assets/ 放测试资源。
9. data/ 放 WAL、Snapshot 等运行时数据。
10. bin/ 放编译产物。
11. docs/ 放项目文档。
12. 不引入 KCP、QUIC、FAISS、RAG、Web 前端。