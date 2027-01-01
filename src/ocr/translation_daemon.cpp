// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "translation_daemon.h"

#include "toolprocess.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace
{
QString languageLabel ( const QString& code )
{
    static const QHash<QString, QString> names = {
        { "zh", "简体中文" },
        { "en", "英语" },
        { "ja", "日语" },
        { "ko", "韩语" },
        { "de", "德语" },
        { "es", "西班牙语" },
        { "fr", "法语" },
        { "it", "意大利语" },
        { "pt", "葡萄牙语" },
        { "ru", "俄语" },
        { "uk", "乌克兰语" },
        { "pl", "波兰语" },
        { "nl", "荷兰语" },
        { "ar", "阿拉伯语" },
        { "tr", "土耳其语" },
        { "cs", "捷克语" },
        { "fi", "芬兰语" },
        { "vi", "越南语" },
    };
    return names.value ( code, code.toUpper () );
}

bool containsChinese ( const QString& text )
{
    static const QRegularExpression han ( QStringLiteral ( "[\\p{Han}]" ) );
    return text.contains ( han );
}

void prepareEnv ( QProcess* proc, bool usingBridge, const QString& folder )
{
    auto env = QProcessEnvironment::systemEnvironment ();
    env.remove ( "QT_PLUGIN_PATH" );
    env.remove ( "QML2_IMPORT_PATH" );
    if ( usingBridge )
    {
        for ( const auto& key : env.keys () )
            if ( key.startsWith ( "NODE_", Qt::CaseInsensitive ) )
                env.remove ( key );
    }
    env.insert ( "QT_QPA_PLATFORM", "offscreen" );
    env.insert ( "LC_ALL", "C.UTF-8" );
    if ( !folder.isEmpty () )
        env.insert ( "XDG_DATA_HOME", folder );
    proc->setProcessEnvironment ( env );
    proc->setStandardErrorFile ( QProcess::nullDevice () );
}
} // namespace

QString LocalTranslationModel::displayTitle () const
{
    return languageLabel ( from ) + " → " + languageLabel ( to );
}

TranslationDaemon& TranslationDaemon::instance ()
{
    static TranslationDaemon daemon;
    return daemon;
}

TranslationDaemon::TranslationDaemon ( QObject* parent )
    : QObject ( parent )
{
}

TranslationDaemon::~TranslationDaemon ()
{
    shutdown ();
}

void TranslationDaemon::discover ()
{
    if ( discovered )
        return;
    discovered = true;
    engine.clear ();
    prefixArgs.clear ();
    models.clear ();

#ifdef Q_OS_WIN
    const QString folderPath = QCoreApplication::applicationDirPath () + "/Tools/Translate/";
    if ( QFileInfo ( folderPath + "node.exe" ).isFile () && QFileInfo ( folderPath + "bridge.cjs" ).isFile () )
    {
        engine     = folderPath + "node.exe";
        prefixArgs = {
            "--permission",
            "--allow-fs-read=" + QDir::toNativeSeparators ( QDir::cleanPath ( folderPath ) ),
            folderPath + "bridge.cjs",
        };
    }
#endif
    if ( engine.isEmpty () )
        engine = QStandardPaths::findExecutable ( "translateLocally" );
    if ( engine.isEmpty () )
        return;

    auto parseList = [ this ] ( const QString& folder, const QString& list )
    {
        static const QRegularExpression row ( R"((?:^|\s)-m\s+(([a-z]{2,3})-([a-z]{2,3})-([a-zA-Z0-9_.-]+))\s*$)" );
        for ( const auto& line : list.split ( '\n' ) )
        {
            const auto m = row.match ( line );
            if ( !m.hasMatch () )
                continue;
            const auto id  = m.captured ( 1 );
            bool       dup = false;
            for ( const auto& existing : models )
                if ( existing.id == id )
                    dup = true;
            if ( !dup )
                models.append ( { id, m.captured ( 2 ), m.captured ( 3 ), m.captured ( 4 ), folder } );
        }
    };

    QProcess probe;
    prepareEnv ( &probe, !prefixArgs.isEmpty (), {} );
    probe.start ( engine, prefixArgs + QStringList{ "-l" } );
    if ( probe.waitForFinished ( 5000 ) )
        parseList ( {}, QString::fromUtf8 ( probe.readAllStandardOutput () ) );
}

bool TranslationDaemon::isAvailable () const
{
    const_cast<TranslationDaemon*> ( this )->discover ();
    return !engine.isEmpty () && !models.isEmpty ();
}

QString TranslationDaemon::enginePath () const
{
    const_cast<TranslationDaemon*> ( this )->discover ();
    return engine;
}

QList<LocalTranslationModel> TranslationDaemon::availableModels () const
{
    const_cast<TranslationDaemon*> ( this )->discover ();
    return models;
}

int TranslationDaemon::chooseBestModel ( const QString& sampleText, bool allowFallback ) const
{
    const_cast<TranslationDaemon*> ( this )->discover ();
    if ( models.isEmpty () )
        return -1;
    const bool    isZh        = containsChinese ( sampleText );
    const QString desiredFrom = isZh ? "zh" : "en";
    const QString desiredTo   = isZh ? "en" : "zh";
    int           best        = -1;
    int           bestScore   = -1;
    for ( int i = 0; i < models.size (); ++i )
    {
        const auto& m     = models[ i ];
        const int   score = ( m.from == desiredFrom ) * 4 + ( m.to == desiredTo ) * 2 + ( m.kind == "base" );
        if ( score > bestScore )
        {
            bestScore = score;
            best      = i;
        }
    }
    if ( best >= 0 && models[ best ].from == desiredFrom && models[ best ].to == desiredTo )
        return best;
    return allowFallback ? best : -1;
}

int TranslationDaemon::reverseModelIndex ( int modelIndex ) const
{
    const_cast<TranslationDaemon*> ( this )->discover ();
    if ( modelIndex < 0 || modelIndex >= models.size () )
        return -1;
    const auto& cur = models[ modelIndex ];
    for ( int i = 0; i < models.size (); ++i )
        if ( models[ i ].from == cur.to && models[ i ].to == cur.from )
            return i;
    return -1;
}

void TranslationDaemon::translate ( const QString& text, int modelIndex, Callback cb )
{
    discover ();
    if ( engine.isEmpty () )
    {
        cb ( {}, "未检测到本地翻译组件。" );
        return;
    }
    if ( modelIndex < 0 || modelIndex >= models.size () )
    {
        cb ( {}, "未找到匹配的本地语言包。" );
        return;
    }
    const auto& model = models[ modelIndex ];
    auto*       proc  = new QProcess ( this );
    prepareEnv ( proc, !prefixArgs.isEmpty (), model.folder );

    auto done = [ proc, cb = std::move ( cb ) ] ( bool ok, const QString& errText )
    {
        const QString out = ok ? QString::fromUtf8 ( proc->readAllStandardOutput () ).trimmed () : QString ();
        proc->deleteLater ();
        if ( !out.isEmpty () )
            cb ( out, {} );
        else
            cb ( {}, errText.isEmpty () ? "本地翻译返回空结果。" : errText );
    };

    connect (
        proc,
        &QProcess::errorOccurred,
        this,
        [ proc, done ] ( QProcess::ProcessError e )
        {
            if ( e == QProcess::FailedToStart )
                done ( false, "启动翻译组件失败：" + proc->errorString () );
        }
    );
    connect (
        proc,
        &QProcess::finished,
        this,
        [ done ] ( int code, QProcess::ExitStatus st )
        {
            done ( code == 0 && st == QProcess::NormalExit, "翻译未完成，请检查语言包。" );
        }
    );
    connect (
        proc,
        &QProcess::started,
        this,
        [ proc, payload = text.toUtf8 () ]
        {
            if ( !payload.isEmpty () )
            {
                proc->write ( payload );
                if ( !payload.endsWith ( '\n' ) )
                    proc->write ( "\n" );
            }
            proc->closeWriteChannel ();
        }
    );
    proc->start ( engine, prefixArgs + QStringList{ "-m", model.id } );
}

void TranslationDaemon::shutdown ()
{
    for ( auto* proc : findChildren<QProcess*> () )
        cancelToolProcess ( proc, this );
}
