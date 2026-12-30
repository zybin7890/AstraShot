// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "translate.h"

#include "profile.h"
#include "theme.h"
#include "toolprocess.h"
#include "ui.h"

#include <algorithm>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDir>
#include <QFrame>
#include <QMenu>
#include <QPlainTextEdit>
#include <QProcess>
#include <QRegularExpression>
#include <QShortcut>
#include <QStandardPaths>
#include <QTimer>
#include <utility>

namespace
{
struct Model
{
    QString        id, from, to, kind, folder;
    static QString name ( const QString& code )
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
            { "vi", "越南语" }
        };
        return names.value ( code, code.toUpper () );
    }
    QString title () const
    {
        return name ( from ) + "   →   " + name ( to );
    }
};

class Translation final : public QDialog
{
    QPlainTextEdit* input      = new QPlainTextEdit;
    QPlainTextEdit* output     = new QPlainTextEdit;
    QLabel*         hint       = label ( "正在查找本地语言包…", "muted" );
    QLabel*         sourceName = label ( "原文", "section" );
    QLabel*         targetName = label ( "译文", "section" );
    QLabel*         count      = label ( "", "hint" );
    QPushButton *   select, *swap, *go, *copy;
    QString         engine;
    QStringList     prefix;
    QList<Model>    models;
    int             current   = -1;
    QProcess*       active    = nullptr;
    bool            busy      = false;
    QMenu*          languages = new QMenu ( this );

    int reverse () const
    {
        if ( current < 0 )
            return -1;
        const auto& m     = models[ current ];
        int         other = -1;
        for ( int i = 0; i < models.size (); ++i )
        {
            const auto& v = models[ i ];
            if ( v.from == m.to && v.to == m.from )
            {
                other = i;
                if ( v.kind == m.kind )
                    break;
            }
        }
        return other;
    }
    void updateButtons ()
    {
        const auto size = input->document ()->characterCount () - 1;
        count->setText ( QString ( "%1 字符" ).arg ( size ) );
        select->setEnabled ( !busy && models.size () > 1 );
        swap->setEnabled ( !busy && reverse () >= 0 );
        copy->setEnabled ( !output->document ()->isEmpty () && !busy );
        input->setReadOnly ( busy );
        go->setEnabled ( busy || ( current >= 0 && size > 0 && !input->toPlainText ().trimmed ().isEmpty () ) );
        go->setText ( busy ? "取消翻译" : "翻译" );
        go->setIcon ( glyph ( busy ? Close : Arrow, Qt::white ) );
    }
    void clearResult ()
    {
        output->clear ();
        if ( current >= 0 )
            hint->setText ( "按 Ctrl+Enter 翻译" );
        updateButtons ();
    }
    void choose ( int index )
    {
        current       = index;
        const auto& m = models[ index ];
        select->setText ( m.title () );
        select->setToolTip ( m.id );
        sourceName->setText ( Model::name ( m.from ) );
        targetName->setText ( Model::name ( m.to ) );
        clearResult ();
    }
    void cancel ()
    {
        auto* p = std::exchange ( active, nullptr );
        if ( !p )
            return;
        cancelToolProcess ( p, this );
        busy = false;
    }
    void launch (
        const QString&                        folder,
        const QStringList&                    args,
        const QByteArray&                     text,
        std::function<void ( bool, QString )> complete
    )
    {
        auto* p = active = new QProcess ( this );
        auto  env        = QProcessEnvironment::systemEnvironment ();
        env.remove ( "QT_PLUGIN_PATH" );
        env.remove ( "QML2_IMPORT_PATH" );
        if ( !prefix.isEmpty () )
            for ( const auto& key : env.keys () )
                if ( key.startsWith ( "NODE_", Qt::CaseInsensitive ) )
                    env.remove ( key );
        env.insert ( "QT_QPA_PLATFORM", "offscreen" );
        env.insert ( "LC_ALL", "C.UTF-8" );
        if ( !folder.isEmpty () )
            env.insert ( "XDG_DATA_HOME", folder );
        p->setProcessEnvironment ( env );
        p->setStandardErrorFile ( QProcess::nullDevice () );
        auto finish = [ this, p, complete = std::move ( complete ) ] ( bool ok )
        {
            if ( active != p )
                return;
            active    = nullptr;
            auto data = ok ? QString::fromUtf8 ( p->readAllStandardOutput () ).trimmed () : QString ();
            p->deleteLater ();
            complete ( !data.isEmpty (), data );
        };
        connect (
            p,
            &QProcess::errorOccurred,
            this,
            [ finish ] ( QProcess::ProcessError e )
            {
                if ( e == QProcess::FailedToStart )
                    finish ( false );
            }
        );
        connect (
            p,
            &QProcess::finished,
            this,
            [ finish ] ( int code, QProcess::ExitStatus state )
            {
                finish ( !code && state == QProcess::NormalExit );
            }
        );
        connect (
            p,
            &QProcess::started,
            this,
            [ p, text ]
            {
                if ( !text.isEmpty () )
                    p->write ( text );
                p->closeWriteChannel ();
            }
        );
        p->start ( engine, prefix + args );
    }
    void run ()
    {
        if ( busy )
        {
            cancel ();
            hint->setText ( "已取消翻译" );
            updateButtons ();
            return;
        }
        if ( active || current < 0 )
            return;
        auto raw = input->toPlainText ().trimmed ().toUtf8 ();
        if ( raw.isEmpty () )
            return;
        output->clear ();
        busy = true;
        updateButtons ();
        hint->setText ( "正在本机翻译…" );
        const auto& m = models[ current ];
        launch (
            m.folder,
            { "-m", m.id },
            raw + '\n',
            [ this ] ( bool ok, QString translated )
            {
                busy = false;
                output->setPlainText ( translated );
                hint->setText ( ok ? "已在本机完成" : "翻译失败，请检查语言包或缩短原文。" );
                updateButtons ();
            }
        );
    }
    void addModels ( const QString& folder, const QString& list )
    {
        static const QRegularExpression row ( R"((?:^|\s)-m\s+(([a-z]{2,3})-([a-z]{2,3})-([a-zA-Z0-9_.-]+))\s*$)" );
        for ( const auto& line : list.split ( '\n' ) )
        {
            const auto m = row.match ( line );
            if ( !m.hasMatch () )
                continue;
            const auto id = m.captured ( 1 );
            if ( std::any_of (
                     models.cbegin (),
                     models.cend (),
                     [ & ] ( const Model& v )
                     {
                         return v.id == id;
                     }
                 ) )
                continue;
            models.append ( { id, m.captured ( 2 ), m.captured ( 3 ), m.captured ( 4 ), folder } );
        }
    }
    void ready ()
    {
        if ( models.isEmpty () )
        {
            hint->setText ( "未找到语言包，请安装 astrashot-lang-en-zh 或导入本地模型。" );
            return;
        }
        const auto                      source = input->toPlainText ();
        static const QRegularExpression han ( QStringLiteral ( "[\\p{Han}]" ) );
        const auto    preferred = source.contains ( han ) ? QStringLiteral ( "zh" ) : QStringLiteral ( "en" );
        const bool    fallback  = PixProfile::values ().value ( "System.Translate.FallbackLanguage" ).toBool ( true );
        const bool    sameLanguage = preferred == "zh";
        const QString dest         = sameLanguage ? "en" : "zh";
        int           index = 0, score = -1;
        for ( int i = 0; i < models.size (); ++i )
        {
            const auto& m = models[ i ];
            auto*       a = languages->addAction ( m.title () + "     " + m.kind );
            connect (
                a,
                &QAction::triggered,
                this,
                [ this, i ]
                {
                    choose ( i );
                }
            );
            const int rank = ( m.from == preferred ) * 4 + ( m.to == dest ) * 2 + ( m.kind == "base" );
            if ( rank > score )
            {
                score = rank;
                index = i;
            }
        }
        choose ( index );
        if ( sameLanguage && !fallback )
            hint->setText ( "原文已经是简体中文。可选择语言后按 Ctrl+Enter 翻译。" );
        else if ( models[ index ].from == preferred && models[ index ].to == dest )
            run ();
    }
    void discover ()
    {
#ifdef Q_OS_WIN
        const auto folderPath = QCoreApplication::applicationDirPath () + "/Tools/Translate/";
        if ( QFileInfo ( folderPath + "node.exe" ).isFile () && QFileInfo ( folderPath + "bridge.cjs" ).isFile () )
        {
            engine = folderPath + "node.exe";
            prefix = {
                "--permission",
                "--allow-fs-read=" + QDir::toNativeSeparators ( QDir::cleanPath ( folderPath ) ),
                folderPath + "bridge.cjs"
            };
        }
#endif
        if ( engine.isEmpty () )
            engine = QStandardPaths::findExecutable ( "translateLocally" );
        if ( engine.isEmpty () )
        {
            hint->setText ( "请先安装 translateLocally 和所需的语言包。" );
            return;
        }
        auto personal = [ this ]
        {
            launch (
                {},
                { "-l" },
                {},
                [ this ] ( bool, QString text )
                {
                    addModels ( {}, text );
                    ready ();
                }
            );
        };
        const QString folder = "/usr/share/astrashot/languages";
        if ( !prefix.isEmpty () || !QDir ( folder + "/translateLocally" ).exists () )
        {
            personal ();
            return;
        }
        launch (
            folder,
            { "-l" },
            {},
            [ this, folder, personal ] ( bool, QString text )
            {
                addModels ( folder, text );
                personal ();
            }
        );
    }
    QWidget* pane ( QLabel* name, QPlainTextEdit* edit, QWidget* extra )
    {
        auto* card = new QFrame;
        card->setObjectName ( "card" );
        auto* body = new QVBoxLayout ( card );
        body->setContentsMargins ( 17, 12, 17, 13 );
        body->setSpacing ( 7 );
        auto* row = new QHBoxLayout;
        row->addWidget ( name );
        row->addStretch ();
        row->addWidget ( extra );
        body->addLayout ( row );
        edit->setStyleSheet ( QString (
            "QPlainTextEdit{font-size:16px;padding:0px;border:none;background:transparent;"
            "color:%1;selection-background-color:%2;selection-color:%1;}"
        )
                .arg ( Theme::tokens ().textPrimary.name (), Theme::tokens ().accentSoft.name ( QColor::HexArgb ) ) );
        edit->document ()->setDocumentMargin ( 1 );
        edit->setTabChangesFocus ( true );
        body->addWidget ( edit, 1 );
        return card;
    }

public:
    explicit Translation ( QString text, QWidget* parent )
        : QDialog ( parent )
    {
        setAttribute ( Qt::WA_DeleteOnClose );
        setWindowTitle ( "AstraShot · 翻译" );
        setObjectName ( "translation" );
        resize ( 682, 500 );
        auto* layout = new QVBoxLayout ( this );
        layout->setContentsMargins ( 20, 18, 20, 18 );
        layout->setSpacing ( 12 );
        auto* top = new QHBoxLayout;
        top->addWidget ( label ( "翻译", "title" ) );
        top->addSpacing ( 3 );
        top->addWidget ( label ( "离线", "badge" ) );
        top->addStretch ();
        select = button (
            "语言",
            Translate,
            "",
            []
            {
            }
        );
        select->setObjectName ( "languagePair" );
        select->setMenu ( languages );
        select->setStyleSheet (
            "QPushButton{padding:6px 25px 6px "
            "10px;}QPushButton::menu-indicator{subcontrol-origin:padding;subcontrol-position:right center;right:7px;}"
        );
        top->addWidget ( select );
        swap = actionButton (
            Exchange,
            "交换语言",
            [ this ]
            {
                const int other = reverse ();
                if ( other < 0 )
                    return;
                const auto result = output->toPlainText ();
                choose ( other );
                if ( !result.isEmpty () )
                    input->setPlainText ( result );
                input->setFocus ();
            }
        );
        swap->setAccessibleName ( "交换语言" );
        swap->setFocusPolicy ( Qt::StrongFocus );
        top->addWidget ( swap );
        layout->addLayout ( top );
        input->setObjectName ( "translateSource" );
        input->setPlainText ( text );
        input->setPlaceholderText ( "输入要翻译的文字" );
        output->setObjectName ( "translateOutput" );
        output->setReadOnly ( true );
        output->setPlaceholderText ( "译文会显示在这里" );
        copy = button (
            "复制译文",
            Copy,
            "",
            [ this ]
            {
                qApp->clipboard ()->setText ( output->toPlainText () );
                hint->setText ( "已复制译文" );
            }
        );
        copy->setObjectName ( "copyTranslation" );
        copy->setStyleSheet ( QString (
            "QPushButton{padding:4px 10px;border:none;color:%1;background:%2;border-radius:5px;}"
            "QPushButton:hover{background:%1;color:#ffffff;}"
            "QPushButton:disabled{background:transparent;color:%3;}"
        )
                .arg (
                    Theme::accentColor ().name (),
                    Theme::tokens ().accentSoft.name ( QColor::HexArgb ),
                    Theme::tokens ().textMuted.name ()
                ) );
        layout->addWidget ( pane ( sourceName, input, count ), 1 );
        layout->addWidget ( pane ( targetName, output, copy ), 1 );
        auto* bottom = new QHBoxLayout;
        hint->setWordWrap ( true );
        bottom->addWidget ( hint, 1 );
        bottom->addWidget ( button (
            "关闭",
            Close,
            "",
            [ this ]
            {
                close ();
            }
        ) );
        go = button (
            "翻译",
            Arrow,
            "primary",
            [ this ]
            {
                run ();
            }
        );
        go->setAccessibleName ( "翻译或取消" );
        go->setMinimumWidth ( 111 );
        go->setToolTip ( "Ctrl+Enter" );
        bottom->addWidget ( go );
        layout->addLayout ( bottom );
        auto* shortcut = new QShortcut ( QKeySequence ( Qt::CTRL | Qt::Key_Return ), this );
        connect (
            shortcut,
            &QShortcut::activated,
            this,
            [ this ]
            {
                if ( go->isEnabled () )
                    go->click ();
            }
        );
        connect (
            input,
            &QPlainTextEdit::textChanged,
            this,
            [ this ]
            {
                clearResult ();
            }
        );
        connect (
            this,
            &QDialog::finished,
            this,
            [ this ]
            {
                cancel ();
            }
        );
        updateButtons ();
        input->setFocus ();
        // Rapidly opening and dismissing the dialog shouldn't launch a model scan.
        QTimer::singleShot (
            0,
            this,
            [ this ]
            {
                if ( isVisible () )
                    discover ();
            }
        );
    }
    ~Translation () override
    {
        cancel ();
    }
};
} // namespace

void translateText ( QString source, QWidget* parent )
{
    auto* dialog = new Translation ( std::move ( source ), parent );
    dialog->open ();
}
