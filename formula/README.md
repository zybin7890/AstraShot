# AstraShot 离线公式识别

框选一行排版公式，按 Shift+E。对照原图校对 LaTeX，再按 Ctrl+Enter 复制。此工具仅生成文本，不执行 LaTeX。手写、低清晰度、复杂矩阵和带有正文的截图容易误识别。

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

模型文件和分词表来自 [RapidAI / RapidLaTeXOCR v0.0.0](https://github.com/RapidAI/RapidLaTeXOCR/releases/tag/v0.0.0)，上游为 [Lukas Blecher / LaTeX-OCR](https://github.com/lukas-blecher/LaTeX-OCR)。模型接口与预处理参考上述项目，保留其 MIT 声明。系统 ONNX Runtime 和 Qt 以动态库方式使用。AstraShot 自有代码的非商业及 Rust 改写限制不用于这些第三方材料。
