# V4 文件格式参考

文件采用 UTF-8，作者工具写 LF 换行。首行是 `MHWI_EQUIPMENT_V4 <集合标识> <块数>`。集合标识为 32 个小写十六进制字符，用于保护重导出时的文件归属。接下来每个目录项占一行，写 `<LOD 0 序号> <块字节数>`，序号递增且允许跳号。正文块紧跟目录，长度包含块末换行。块数为零时只有首行。

每块首行依次写 `0 ordinal record streamOffset verticesBefore indexBase firstIndex vertices indices vbBytes ibBytes stride positionSHA256 topologySHA256 keyCount`。同基名确定模型候选，每块仍须与该模型对应的实际几何配对。随后按顺序写键，`"键名" all x y z` 表示统一位移，`"键名" indexed` 后逐行写 `顶点序号 x y z`，省略的顶点位移为零。每个键以单独一行 `end` 结束。
