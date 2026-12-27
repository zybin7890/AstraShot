# AstraShot 中英离线语言包

`astrashot-lang-en-zh` 2.0-1 适用于 Debian 13。它只提供 Mozilla 的英文与简体中文双向模型，以及 AstraShot 为 translateLocally 准备的两组配置。语言包架构为 `all`，翻译引擎需另装。下面选用的引擎包仅适用于 `amd64`。

## 安装

在放有两个 DEB 和各自校验文件的目录执行。引擎已就绪时，可以跳过引擎校验并只安装语言包。

~~~bash
sha256sum -c engine.sha256 &&
sha256sum -c astrashot-lang-en-zh_2.0-1_all.deb.sha256 &&
sudo apt install ./translateLocally-v0.0.2+8e31cff-Ubuntu-20.04.x86-64.deb \
                 ./astrashot-lang-en-zh_2.0-1_all.deb
~~~

引擎来自 [translateLocally 官方预发布页](https://github.com/XapaJIaMnu/translateLocally/releases/tag/latest) 的 [Ubuntu 20.04 x86-64 原包](https://github.com/XapaJIaMnu/translateLocally/releases/download/latest/translateLocally-v0.0.2%2B8e31cff-Ubuntu-20.04.x86-64.deb)，Debian 包名为 `translatelocally`，版本为 `0.0.2`。在 Debian 13 上请交由 apt 正常解析依赖。离线安装需要事先备好依赖，翻译时无需联网。

上游使用可变的 `latest` 标签。[发布记录](https://api.github.com/repos/XapaJIaMnu/translateLocally/releases/tags/latest) 中的资产编号为 `200570407`，大小为 10,882,730 字节。上游没有为该附件提供 SHA-256。这里的 [engine.sha256](engine.sha256) 来自对原包的独立计算，不能代替上游签名。如链接失效或散列不符，请先核对版本和来源。

## 验证

安装后的两组文件位于 `/usr/share/astrashot/languages/translateLocally/astra-enzh-base/` 与 `astra-zhen-base/`。只给翻译子进程指定数据根目录即可，无需修改桌面会话或个人配置。用普通用户运行以下命令，确认列表里有两个模型且两次翻译都有相应语言的输出。

~~~bash
data=/usr/share/astrashot/languages
XDG_DATA_HOME="$data" translateLocally -l
printf '%s\n' 'Hello, world.' | XDG_DATA_HOME="$data" translateLocally -m en-zh-base
printf '%s\n' '你好，世界。' | XDG_DATA_HOME="$data" translateLocally -m zh-en-base
(cd "$data/translateLocally" && sha256sum --strict -c /usr/share/doc/astrashot-lang-en-zh/{models,profiles}.sha256)
~~~

## 从已有模型离线构建

在 Debian 13 安装有 Bash、GNU coreutils、findutils、awk 和 dpkg 的环境中，以普通用户执行。下面假定当前目录包含 `bundle/` 和 `testpack/translateLocally/`。第二个目录应按 [models.sha256](models.sha256) 的相对路径存放 7 个原文件。4 份配置从本目录的 `profiles/` 读取。

~~~bash
bash bundle/build.sh testpack/translateLocally dist
(cd dist && sha256sum -c astrashot-lang-en-zh_2.0-1_all.deb.sha256)
~~~

产物为 `dist/astrashot-lang-en-zh_2.0-1_all.deb` 和同名 `.deb.sha256`。脚本不访问网络，不要求 root 权限，不执行翻译引擎，也没有安装后脚本。只检查输入和组装目录时使用 `bash bundle/build.sh --check testpack/translateLocally`。构建默认使用 `SOURCE_DATE_EPOCH=1743096530`，对应所选记录的最后修改时间，统一属主、时间、文件模式、排序和 xz 线程数。比较重建结果时请使用同一版本的 Debian 工具和相同的时间戳。

若只有本目录的源码，可先从 [Mozilla 附件清单](provenance/models.tsv) 逐项取得 7 个文件，保持第一列的目录及文件名。下例需要 Bash 和 curl，下载与离线构建是两个独立步骤。只在新目录中执行。

~~~bash
(
  set -eu
  mkdir models
  {
    read -r header
    while IFS=$'\t' read -r path sha bytes url record modified; do
      mkdir -p "models/${path%/*}"
      curl --fail --location --proto '=https' --output "models/$path" "$url"
    done
  } < bundle/provenance/models.tsv
  (cd models && sha256sum --strict -c ../bundle/models.sha256)
  bash bundle/build.sh models dist
)
~~~

## 模型来源与许可

7 个未修改的文件共 121,162,827 字节，依据 [Mozilla Remote Settings 记录](https://firefox.settings.services.mozilla.com/v1/buckets/main/collections/translations-models/records) 中 `en` 与 `zh-Hans` 之间的 `2.0` 双向数据选取。清单保存原始下载地址、大小、SHA-256 和记录 ID。对应上游版本提供[英译中](https://github.com/mozilla/firefox-translations-models/tree/e7957fc407441a5e3e35bbcbf9d60d9b35764618/models/base/enzh)、[中译英](https://github.com/mozilla/firefox-translations-models/tree/e7957fc407441a5e3e35bbcbf9d60d9b35764618/models/base/zhen) 的压缩原件及元数据。

- Mozilla Firefox Translations 项目及贡献者的模型与原始元数据遵循仓库的 [MPL 2.0](https://github.com/mozilla/firefox-translations-models/blob/e7957fc407441a5e3e35bbcbf9d60d9b35764618/LICENSE)。原文件可按其许可独立使用、替换和分发。AstraShot 的自有许可限制不适用于这些材料。
- 自有脚本、配置和说明沿用 [AstraShot LICENSE](LICENSE)。[copyright](copyright) 和 [第三方许可全文](third-party/MPL-2.0.txt) 随包安装至 `/usr/share/doc/astrashot-lang-en-zh/`。
- 外部引擎独立分发，项目代码见 [translateLocally MIT 许可](https://github.com/XapaJIaMnu/translateLocally/blob/8e31cffc9a58372e4262332d8d0ffbc3201b711f/LICENCE.md)。其第三方依赖各自保留原有许可。
