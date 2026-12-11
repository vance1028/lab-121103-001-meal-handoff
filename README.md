# 车厢补餐联合演练台

本地合成设备为 Linux x86_64 ELF，随件提供各自调试符号。用 `sh run.sh build` 核验并准备设备文件，用 `sh run.sh run normal front` 运行正常工况的前柜。可用工况为 normal 和 boundary，可用设备为 front、rear、desk。三台的运行表记录同一场的设备事件，各有自己的运行进程和本地时钟。回执结尾的 exit_stock_delta 为该次物理离柜总量，只供核对整体非侵入性。

各数据集的单位和设备观察量见 protocol.md。

随件 C++17 工具 fixture/receipt_fields.cpp 用于从保存的同一轮控制台输出读取原始回执行。可用 c++ -std=c++17 fixture/receipt_fields.cpp -o build/receipt_fields 构建。它不读取运行时采样或正式柜间办理数据。
