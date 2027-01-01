// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "shortcut_registry.h"

#include "profile.h"

#include <QJsonObject>
#include <QKeyEvent>
#include <QSettings>

namespace
{
bool importedGlobalTray ( const GlobalActionDef& def )
{
    if ( def.pixpinKey.isEmpty () )
        return def.defaultTray;
    const auto item = PixProfile::values ().value ( def.pixpinKey ).toObject ();
    return item.value ( "v" ).toObject ().value ( "showOnTray" ).toBool ( def.defaultTray );
}

QString normalizeSequence ( const QString& text )
{
    const auto trimmed = text.trimmed ();
    if ( trimmed.isEmpty () )
        return {};
    const auto seq = QKeySequence::fromString ( trimmed, QKeySequence::PortableText );
    if ( seq.isEmpty () )
        return trimmed;
    return seq.toString ( QKeySequence::PortableText );
}

int normalizeKeyCode ( int key )
{
    if ( key == Qt::Key_Enter )
        return Qt::Key_Return;
    switch ( key )
    {
    case Qt::Key_ParenRight:
        return Qt::Key_0;
    case Qt::Key_Exclam:
        return Qt::Key_1;
    case Qt::Key_At:
        return Qt::Key_2;
    case Qt::Key_NumberSign:
        return Qt::Key_3;
    case Qt::Key_Dollar:
        return Qt::Key_4;
    case Qt::Key_Percent:
        return Qt::Key_5;
    case Qt::Key_AsciiCircum:
        return Qt::Key_6;
    case Qt::Key_Ampersand:
        return Qt::Key_7;
    case Qt::Key_Asterisk:
        return Qt::Key_8;
    case Qt::Key_ParenLeft:
        return Qt::Key_9;
    case Qt::Key_Underscore:
        return Qt::Key_Minus;
    case Qt::Key_Plus:
        return Qt::Key_Equal;
    case Qt::Key_BraceLeft:
        return Qt::Key_BracketLeft;
    case Qt::Key_BraceRight:
        return Qt::Key_BracketRight;
    case Qt::Key_AsciiTilde:
        return Qt::Key_QuoteLeft;
    case Qt::Key_Bar:
        return Qt::Key_Backslash;
    case Qt::Key_Colon:
        return Qt::Key_Semicolon;
    case Qt::Key_QuoteDbl:
        return Qt::Key_Apostrophe;
    case Qt::Key_Less:
        return Qt::Key_Comma;
    case Qt::Key_Greater:
        return Qt::Key_Period;
    case Qt::Key_Question:
        return Qt::Key_Slash;
    default:
        return key;
    }
}
} // namespace

const QList<GlobalActionDef>& ShortcutRegistry::globalActions ()
{
    static const QList<GlobalActionDef> list = {
        { "capture", "截图", "Ctrl+1", {}, true, "focus" },
        { "delay", "自定义 / 延时截图", {}, "Action.Custom screenshot#s.win", true, "timer" },
        { "copy", "截图并复制", {}, "Action.Screenshot and copy#s.win", true, "copy" },
        { "pin", "剪贴板贴图", {}, "Action.Pin#s.win", true, "pin" },
        { "restore", "恢复上次关闭的贴图", {}, "Action.Restore last closed#s.win", true, "undo" },
        { "switchGroup", "切换贴图组", {}, "Action.Switch pin group#s.win", false, "exchange" },
        { "closePins", "关闭所有贴图窗口", {}, "Action.Close all pin window#s.win", true, "close" },
        { "toggle", "隐藏或显示所有贴图", {}, {}, true, "eye" },
        { "pinSelected", "贴图当前选中文件", {}, "Action.Pin selected file#s.win", false, "open" },
        { "toggleOthers", "隐藏或显示选中以外的贴图", {}, {}, false, "regions" },
        { "toggleThrough", "开关鼠标穿透", {}, {}, false, "select" },
        { "disableOthers", "禁用或恢复其他快捷键", {}, {}, false, "pause" },
        { "collage", "打开拼图窗口", {}, {}, true, "collage" },
    };
    return list;
}

const QList<LocalShortcutDef>& ShortcutRegistry::localShortcuts ()
{
    static const QList<LocalShortcutDef> list = {
        // Common: 截图与贴图
        { ShortcutCategory::Common, "common.close", "关闭", "Esc", {} },
        { ShortcutCategory::Common, "common.closeAlt", "关闭（备用键）", {}, "BIShortcut.pixpin.1#s.win" },
        { ShortcutCategory::Common, "common.copy", "复制图像", "Ctrl+C", {} },
        { ShortcutCategory::Common, "common.save", "保存到文件", "Ctrl+S", {} },
        { ShortcutCategory::Common, "common.quickSave", "快速保存", "Ctrl+Shift+S", {} },
        { ShortcutCategory::Common, "common.print", "打印", "Ctrl+P", {} },
        { ShortcutCategory::Common, "common.ocrCopy", "检测文本并复制", "Shift+C", {} },
        { ShortcutCategory::Common, "common.undo", "撤销标注", "Ctrl+Z", {} },
        { ShortcutCategory::Common, "common.redo", "重做标注", "Ctrl+Y", {} },
        { ShortcutCategory::Common, "common.clearMarks", "清除所有标注", "Ctrl+Shift+Z", {} },
        { ShortcutCategory::Common, "common.editMarks", "允许二次编辑标注", "Ctrl+E", {} },
        { ShortcutCategory::Common, "common.magnifier", "显示放大镜 / 辅助线", "Alt", {} },
        { ShortcutCategory::Common, "common.copyColor", "复制颜色", "C", {} },
        { ShortcutCategory::Common, "common.copyCoord", "复制鼠标坐标", "Alt+C", {} },
        { ShortcutCategory::Common, "common.colorFormat", "切换颜色格式", "Shift", {} },
        { ShortcutCategory::Common, "common.translate", "原位翻译", "F", "BIShortcut.pixpin.67#s.win" },
        { ShortcutCategory::Common, "common.docOcr", "文档识别", "Shift+E", {} },
        { ShortcutCategory::Common, "common.tableOcr", "表格识别", "Shift+Q", {} },
        { ShortcutCategory::Common, "common.latexOcr", "LaTeX 公式识别", "Shift+F", {} },
        { ShortcutCategory::Common, "common.collage", "加入拼图窗口", "Alt+D", {} },
        { ShortcutCategory::Common, "common.cursorUp", "移动光标向上", {}, "BIShortcut.pixpin.12#s.win" },
        { ShortcutCategory::Common, "common.cursorDown", "移动光标向下", {}, "BIShortcut.pixpin.13#s.win" },
        { ShortcutCategory::Common, "common.cursorLeft", "移动光标向左", {}, "BIShortcut.pixpin.14#s.win" },
        { ShortcutCategory::Common, "common.cursorRight", "移动光标向右", {}, "BIShortcut.pixpin.15#s.win" },
        { ShortcutCategory::Common, "common.toolShape", "标注：几何图形", "Shift+1", {} },
        { ShortcutCategory::Common, "common.toolPolyline", "标注：折线 / 直线", "Shift+2", {} },
        { ShortcutCategory::Common, "common.toolArrow", "标注：箭头", "Shift+3", {} },
        { ShortcutCategory::Common, "common.toolIndex", "标注：序号", "Shift+4", {} },
        { ShortcutCategory::Common, "common.toolPen", "标注：铅笔", "Shift+5", {} },
        { ShortcutCategory::Common, "common.toolHighlight", "标注：荧光笔", "Shift+6", {} },
        { ShortcutCategory::Common, "common.toolMosaic", "标注：马赛克", "Shift+7", {} },
        { ShortcutCategory::Common, "common.toolText", "标注：文字", "Shift+8", {} },
        { ShortcutCategory::Common, "common.toolEraser", "标注：橡皮擦", "Shift+9", {} },
        { ShortcutCategory::Common, "common.toolSpotlight", "标注：聚光灯", "Shift+0", {} },
        { ShortcutCategory::Common, "common.toolCutout", "消除背景", "Shift+B", {} },
        { ShortcutCategory::Common, "common.toolWatermark", "水印", "Shift+-", {} },
        { ShortcutCategory::Common, "common.toolLoupe", "放大镜标注", "Shift+=", {} },
        { ShortcutCategory::Common, "common.autoMosaic", "原位自动马赛克", "Shift+[", {} },
        { ShortcutCategory::Common, "common.wheelUp", "模拟滚轮上滚", "=", {} },
        { ShortcutCategory::Common, "common.wheelDown", "模拟滚轮下滚", "-", {} },

        // Capture: 截图
        { ShortcutCategory::Capture, "capture.pin", "贴图", "Ctrl+T", {} },
        { ShortcutCategory::Capture, "capture.copy", "复制图像", "Return", {} },
        { ShortcutCategory::Capture, "capture.toggleCursor", "显示 / 隐藏光标", "`", {} },
        { ShortcutCategory::Capture, "capture.selectAll", "选择屏幕或全部", "Ctrl+A", {} },
        { ShortcutCategory::Capture, "capture.prevCrop", "上一个截图区域", "R", {} },
        { ShortcutCategory::Capture, "capture.nextCrop", "下一个截图区域", "Shift+R", {} },
        { ShortcutCategory::Capture, "capture.prevShot", "上一条截图记录", ",", {} },
        { ShortcutCategory::Capture, "capture.nextShot", "下一条截图记录", ".", {} },
        { ShortcutCategory::Capture, "capture.toggleQr", "启用 / 禁用二维码检测", "Q", {} },
        { ShortcutCategory::Capture, "capture.longShot", "长截图", "L", {} },
        { ShortcutCategory::Capture, "capture.record", "录屏", "G", {} },
        { ShortcutCategory::Capture, "capture.pauseRecord", "暂停 / 继续录制", {}, {} },
        { ShortcutCategory::Capture, "capture.move", "微移选区", "Up / Down / Left / Right", {} },
        { ShortcutCategory::Capture, "capture.shrink", "向内收缩选区", "Shift+方向键", {} },
        { ShortcutCategory::Capture, "capture.expand", "向外扩展选区", "Ctrl+方向键", {} },
        { ShortcutCategory::Capture, "capture.detectMode", "切换元素 / 窗口检测", "Tab", {} },
        { ShortcutCategory::Capture, "capture.nextMode", "切换截图模式", "Ctrl+Tab", {} },
        { ShortcutCategory::Capture, "capture.toggleBar", "隐藏 / 显示标注栏", "Space", {} },
        { ShortcutCategory::Capture, "capture.help", "快捷键提示", "F1", {} },
        { ShortcutCategory::Capture, "capture.windowPin", "实时窗口贴图", "Alt+W", {} },
        { ShortcutCategory::Capture, "capture.coordMode", "切换相对 / 屏幕坐标", "P", {} },
        { ShortcutCategory::Capture, "capture.refresh", "刷新底图", "F5", {} },

        // LongShot: 长截图
        { ShortcutCategory::LongShot, "long.auto", "自动滚动截图", "A", {} },
        { ShortcutCategory::LongShot, "long.cropStart", "裁上方或左侧", "J", {} },
        { ShortcutCategory::LongShot, "long.cropEnd", "裁下方或右侧", "K", {} },
        { ShortcutCategory::LongShot, "long.toggle", "开始或停止", "L", {} },
        { ShortcutCategory::LongShot, "long.edit", "进入编辑", "E", {} },

        // PinWindow: 贴图窗口
        { ShortcutCategory::PinWindow, "pin.destroy", "销毁贴图", "Ctrl+D", {} },
        { ShortcutCategory::PinWindow, "pin.destroyAlt", "销毁贴图（备用）", "Shift+Esc", {} },
        { ShortcutCategory::PinWindow, "pin.lock", "锁定", "L", {} },
        { ShortcutCategory::PinWindow, "pin.paste", "从剪贴板贴图", "Ctrl+V", {} },
        { ShortcutCategory::PinWindow, "pin.top", "置顶", "T", {} },
        { ShortcutCategory::PinWindow, "pin.annotate", "显示标注栏", "Space", {} },
        { ShortcutCategory::PinWindow, "pin.shadow", "窗口阴影", "Y", {} },
        { ShortcutCategory::PinWindow, "pin.settings", "打开配置", "Ctrl+Shift+P", {} },
        { ShortcutCategory::PinWindow, "pin.thumbnail", "切换缩略图", "R", {} },
        { ShortcutCategory::PinWindow, "pin.rename", "设置标题（原位）", "F2", {} },
        { ShortcutCategory::PinWindow, "pin.hideMarks", "临时隐藏标注", "H", {} },
        { ShortcutCategory::PinWindow, "pin.newGroup", "移到新分组", "G", {} },
        { ShortcutCategory::PinWindow, "pin.hideOthers", "隐藏其他贴图", "V", {} },
        { ShortcutCategory::PinWindow, "pin.hideSelected", "隐藏选中贴图", "B", {} },
        { ShortcutCategory::PinWindow, "pin.selectAllVisible", "选中所有可见贴图", "Shift+A", {} },
        { ShortcutCategory::PinWindow, "pin.cycle", "切换活动贴图", "Tab", {} },

        // ImagePin: 图像贴图
        { ShortcutCategory::ImagePin, "img.selectAllText", "全选已识别文本", "Ctrl+A", {} },
        { ShortcutCategory::ImagePin, "img.rotateRight", "向右旋转 90°", "1", {} },
        { ShortcutCategory::ImagePin, "img.rotateLeft", "向左旋转 90°", "2", {} },
        { ShortcutCategory::ImagePin, "img.flipH", "水平翻转", "3", {} },
        { ShortcutCategory::ImagePin, "img.flipV", "垂直翻转", "4", {} },
        { ShortcutCategory::ImagePin, "img.grayscale", "灰度化", "5", {} },
        { ShortcutCategory::ImagePin, "img.invert", "反色", "6", {} },
        { ShortcutCategory::ImagePin, "img.brighter", "亮度 +10%", "7", {} },
        { ShortcutCategory::ImagePin, "img.darker", "亮度 -10%", "8", {} },
        { ShortcutCategory::ImagePin, "img.opacityUp", "不透明度 +10%", "]", {} },
        { ShortcutCategory::ImagePin, "img.opacityDown", "不透明度 -10%", "[", {} },
        { ShortcutCategory::ImagePin, "img.reset", "重置图像处理", "0", {} },
        { ShortcutCategory::ImagePin, "img.textSelect", "原位文本选择", "E", {} },
        { ShortcutCategory::ImagePin, "img.qr", "识别二维码", "Shift+D", {} },

        // DynamicPin: 动态贴图
        { ShortcutCategory::DynamicPin, "dyn.playPause", "播放 / 暂停", "Space", {} },
        { ShortcutCategory::DynamicPin, "dyn.prevFrame", "上一帧", "Left", {} },
        { ShortcutCategory::DynamicPin, "dyn.nextFrame", "下一帧", "Right", {} },
        { ShortcutCategory::DynamicPin, "dyn.faster", "加速", "Up", {} },
        { ShortcutCategory::DynamicPin, "dyn.slower", "减速", "Down", {} },
        { ShortcutCategory::DynamicPin, "dyn.resetSpeed", "恢复 1.0x 原速", "R", {} },

        // TextPin: 文本贴图
        { ShortcutCategory::TextPin, "text.copyPlain", "复制纯文本", "Ctrl+Shift+C", {} },
        { ShortcutCategory::TextPin, "text.copyHtml", "复制 HTML", "Ctrl+Alt+C", {} },
        { ShortcutCategory::TextPin, "text.ignoreFormat", "忽略格式", {}, "BIShortcut.Text.1#s.win" },

        // WindowPin: 窗口贴图
        { ShortcutCategory::WindowPin, "win.freeze", "固定为静态贴图", "P", {} },
        { ShortcutCategory::WindowPin, "win.rotateRight", "向右旋转 90°", "1", {} },
        { ShortcutCategory::WindowPin, "win.rotateLeft", "向左旋转 90°", "2", {} },
        { ShortcutCategory::WindowPin, "win.flipH", "水平翻转", "3", {} },
        { ShortcutCategory::WindowPin, "win.flipV", "垂直翻转", "4", {} },
        { ShortcutCategory::WindowPin, "win.reset", "还原方向", "0", {} },
    };
    return list;
}

QString ShortcutRegistry::categoryTitle ( ShortcutCategory category )
{
    switch ( category )
    {
    case ShortcutCategory::Common:
        return "截图与贴图";
    case ShortcutCategory::Capture:
        return "截图";
    case ShortcutCategory::LongShot:
        return "长截图";
    case ShortcutCategory::PinWindow:
        return "贴图窗口";
    case ShortcutCategory::ImagePin:
        return "图像贴图";
    case ShortcutCategory::DynamicPin:
        return "动态贴图";
    case ShortcutCategory::TextPin:
        return "文本贴图";
    case ShortcutCategory::WindowPin:
        return "窗口贴图";
    }
    return {};
}

QList<LocalShortcutDef> ShortcutRegistry::localShortcutsIn ( ShortcutCategory category )
{
    QList<LocalShortcutDef> out;
    for ( const auto& def : localShortcuts () )
        if ( def.category == category )
            out.append ( def );
    return out;
}

QString ShortcutRegistry::globalKey ( const QString& id )
{
    QSettings prefs;
    for ( const auto& def : globalActions () )
    {
        if ( def.id != id )
            continue;
        if ( prefs.contains ( "keys/" + id ) )
            return prefs.value ( "keys/" + id ).toString ().trimmed ();
        // Respect explicitly cleared PixPin bindings — never invent a shortcut.
        if ( id == "toggle" && !PixProfile::values ().isEmpty () )
            return {};
        return def.defaultKey;
    }
    return {};
}

void ShortcutRegistry::setGlobalKey ( const QString& id, const QString& portableSequence )
{
    QSettings prefs;
    prefs.setValue ( "keys/" + id, normalizeSequence ( portableSequence ) );
}

bool ShortcutRegistry::globalShowOnTray ( const QString& id )
{
    QSettings prefs;
    for ( const auto& def : globalActions () )
    {
        if ( def.id == id )
            return prefs.value ( "keys/tray/" + id, importedGlobalTray ( def ) ).toBool ();
    }
    return false;
}

void ShortcutRegistry::setGlobalShowOnTray ( const QString& id, bool show )
{
    QSettings prefs;
    prefs.setValue ( "keys/tray/" + id, show );
}

QString ShortcutRegistry::localKey ( const QString& id )
{
    QSettings prefs;
    for ( const auto& def : localShortcuts () )
    {
        if ( def.id != id )
            continue;
        if ( prefs.contains ( "localKeys/" + id ) )
            return prefs.value ( "localKeys/" + id ).toString ().trimmed ();
        if ( id == "common.translate" )
        {
            const auto imported = PixProfile::translationKey ();
            if ( !imported.isEmpty () )
                return imported;
            if ( PixProfile::clearedShortcut ( "BIShortcut.pixpin.67#s.win" ) )
                return {};
        }
        if ( !def.pixpinKey.isEmpty () && PixProfile::clearedShortcut ( def.pixpinKey ) )
            return {};
        return def.defaultKey;
    }
    return {};
}

void ShortcutRegistry::setLocalKey ( const QString& id, const QString& portableSequence )
{
    QSettings prefs;
    prefs.setValue ( "localKeys/" + id, normalizeSequence ( portableSequence ) );
}

bool ShortcutRegistry::matchesLocal ( const QString& id, int key, Qt::KeyboardModifiers mods )
{
    const auto text = localKey ( id );
    if ( text.isEmpty () )
        return false;
    const auto seq = QKeySequence::fromString ( text, QKeySequence::PortableText );
    if ( seq.count () != 1 )
        return false;
    const auto expected     = seq[ 0 ];
    const auto cleanMods    = mods & ( Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier );
    const auto expectedMods = expected.keyboardModifiers ()
                            & ( Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier );
    return normalizeKeyCode ( expected.key () ) == normalizeKeyCode ( key ) && expectedMods == cleanMods;
}

bool ShortcutRegistry::matchesLocal ( const QString& id, const QKeyEvent* event )
{
    return event && matchesLocal ( id, event->key (), event->modifiers () );
}

void ShortcutRegistry::resetAllGlobal ()
{
    QSettings prefs;
    for ( const auto& def : globalActions () )
    {
        prefs.remove ( "keys/" + def.id );
        prefs.remove ( "keys/tray/" + def.id );
    }
}

void ShortcutRegistry::resetAllLocal ()
{
    QSettings prefs;
    for ( const auto& def : localShortcuts () )
        prefs.remove ( "localKeys/" + def.id );
}

void ShortcutRegistry::clearAllGlobal ()
{
    QSettings prefs;
    for ( const auto& def : globalActions () )
        prefs.setValue ( "keys/" + def.id, QString () );
}
