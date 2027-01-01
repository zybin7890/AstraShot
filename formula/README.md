# AstraShot 离线公式识别

框选一条排版公式或一个独立矩阵，按 Shift+E。对照原图校对 LaTeX，再按 Ctrl+Enter 复制。此工具只生成文本，不执行 LaTeX。

## 矩阵

把左右括号一起框入，尽量避开正文、行号和等式的其他部分。在第一遍识别把矩阵当成多个分数、置信度较低时，组件会尝试分行分列，再用两次一致的识别结果还原 LaTeX。例如

```tex
\begin{pmatrix}1&2\\3&4\end{pmatrix}
```

这条识别路径面向圆括号或方括号包围的 2 至 4 行、2 至 4 列矩阵。元素宜为整数、单个字母或希腊字母。请留意负号和形近字符。单行、单列、嵌套分式、手写公式和模糊截图仍可能误读。

1.8.1 会在一组 6 至 8 个元素读不一致时，把它拆成两组重试。每组仍要求至少两次识别结果一致，否则沿用原先的整式识别。这样可以减少重复字母漏读。独立新增的 40 张印刷矩阵中，1.8.0 读对 26 张，1.8.1 读对 31 张。含大量相同字符的矩阵尤其需要逐格校对。

## Debian 13 amd64 构建

使用系统 Qt 6、ONNX Runtime、GCC 14、dpkg-dev 和 pkg-config。模型单独下载，构建时逐一校验 SHA-256。解压后的组件约占 171 MiB 磁盘。该独立进程从标准输入读取单张 PNG，向标准输出写入 UTF-8 LaTeX，关闭对话框就停止识别。模型只在调用时载入。

```bash
sudo apt install g++ qt6-base-dev libonnxruntime-dev pkg-config dpkg-dev curl
mkdir -p models
for file in tokenizer.json decoder.onnx encoder.onnx image_resizer.onnx; do
    curl -fL -o "models/$file" "https://github.com/RapidAI/RapidLaTeXOCR/releases/download/v0.0.0/$file"
done
bash formula/debian.sh ./models ./dist
```

模型文件和分词表来自 [RapidAI / RapidLaTeXOCR v0.0.0](https://github.com/RapidAI/RapidLaTeXOCR/releases/tag/v0.0.0)，上游为 [Lukas Blecher / LaTeX-OCR](https://github.com/lukas-blecher/LaTeX-OCR)。模型接口与预处理参考上述项目，保留其 MIT 声明。系统 ONNX Runtime 和 Qt 以动态库方式使用。AstraShot 自有代码适用[项目自定义许可](../LICENSE)。第三方材料保留各自的原许可。
