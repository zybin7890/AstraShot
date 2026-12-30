#include "profile.h"
#include "studio.h"
#include "theme.h"

#include <algorithm>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QShortcut>
#include <QSignalBlocker>

namespace
{
class GroupChoice final : public QComboBox
{
    void paintEvent ( QPaintEvent* event ) override
    {
        QComboBox::paintEvent ( event );
        QPainter p ( this );
        p.setRenderHint ( QPainter::Antialiasing );
        p.setPen ( QPen ( QColor ( "#587985" ), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
        p.translate ( width () - 15, height () / 2 );
        p.drawPolyline ( QPolygonF{ { -4, -2 }, { 0, 2 }, { 4, -2 } } );
    }
};
const QStringList groupColors = { "#3b82f6", "#06b6d4", "#8059cd", "#c33b72", "#c86c19", "#467b37" };
QIcon             dot ( QColor color )
{
    QPixmap image ( 32, 32 );
    image.fill ( Qt::transparent );
    QPainter p ( &image );
    p.setRenderHint ( QPainter::Antialiasing );
    p.setBrush ( color );
    p.setPen ( Qt::NoPen );
    p.drawEllipse ( 3, 3, 26, 26 );
    p.end ();
    return QIcon ( image );
}
QString escaped ( QString s )
{
    return s.replace ( "&", "&&" );
}
} // namespace

QList<PinWindow*> Studio::currentPins () const
{
    QList<PinWindow*> result;
    for ( auto w : pins )
        if ( w && w->groupId () == group )
            result << w.data ();
    return result;
}
int Studio::lastClosed () const
{
    for ( int i = int ( recentlyClosed.size () ) - 1; i >= 0; --i )
        if ( recentlyClosed[ i ].group == group )
            return i;
    return -1;
}
void Studio::exitPassing ()
{
    for ( auto w : std::as_const ( pins ) )
        if ( w )
            w->stopPassing ();
    emit groupsChanged ();
}
void Studio::updateGroup ()
{
    const auto& g = groups[ group ];
    groupButton->setIcon ( dot ( g.color ) );
    groupButton->setToolTip ( "贴图分组 · " + g.name + "    G" );
    for ( auto w : currentPins () )
        w->assignGroup ( group, g.name, g.color, g.locked );
    emit groupsChanged ();
}
void Studio::chooseGroup ( int id )
{
    if ( !groups.contains ( id ) || id == group )
        return;
    group = id;
    // Closing a real-time source synchronously removes it from pins.
    const auto snapshot = pins;
    for ( auto w : snapshot )
        if ( w )
        {
            const bool visible = w->groupId () == group;
            if ( !visible && w->isLive () )
                w->replaced ( true );
            else
            {
                w->stopPassing ();
                w->setVisible ( visible );
            }
        }
    updateGroup ();
    if ( !tray && !groupPanel && !isVisible () && currentPins ().isEmpty () )
        showHome ();
}
void Studio::groupMenu ( QMenu* menu )
{
    auto list = menu->addMenu ( glyph ( Palette ), "贴图分组" );
    connect (
        list,
        &QMenu::aboutToShow,
        this,
        [ this, list ]
        {
            list->clear ();
            for ( auto it = groups.cbegin (); it != groups.cend (); ++it )
            {
                auto id    = it.key ();
                auto entry = list->addAction (
                    dot ( it->color ),
                    escaped ( it->name ) + ( it->locked ? " · 已锁定" : "" ),
                    [ this, id ]
                    {
                        chooseGroup ( id );
                    }
                );
                entry->setCheckable ( true );
                entry->setChecked ( group == id );
            }
            list->addSeparator ();
            list->addAction (
                glyph ( Settings ),
                "新建与管理分组…",
                [ this ]
                {
                    groupManager ();
                }
            );
            list->addAction (
                glyph ( Lock ),
                groups[ group ].locked ? "解锁本组" : "锁定本组",
                [ this ]
                {
                    groups[ group ].locked = !groups[ group ].locked;
                    updateGroup ();
                }
            );
        }
    );
    auto exit = menu->addAction (
        glyph ( Back ),
        "退出全部鼠标穿透",
        [ this ]
        {
            exitPassing ();
        }
    );
    connect (
        menu,
        &QMenu::aboutToShow,
        this,
        [ this, exit ]
        {
            exit->setVisible (
                std::any_of (
                    pins.cbegin (),
                    pins.cend (),
                    [] ( auto w )
                    {
                        return w && w->passesInput ();
                    }
                )
            );
        }
    );
}
void Studio::groupManager ( PinWindow* selected, bool moveToNew )
{
    if ( moveToNew && ( !selected || selected->isLocked () ) )
        return;
    if ( moveToNew && groupPanel )
    {
        if ( auto dialog = groupPanel->findChild<QDialog*> ( "groupEdit" ); dialog && dialog->isVisible () )
        {
            dialog->raise ();
            return;
        }
        groupPanel->reject ();
    }
    if ( groupPanel )
    {
        if ( selected )
        {
            auto list = groupPanel->findChild<QListWidget*> ();
            for ( int i = 0; i < list->count (); ++i )
            {
                auto item = list->item ( i );
                if ( item->data ( Qt::UserRole ).value<PinWindow*> () == selected && !selected->isLocked () )
                    item->setCheckState ( Qt::Checked );
            }
        }
        groupPanel->showNormal ();
        groupPanel->raise ();
        groupPanel->activateWindow ();
        return;
    }
    auto panel = new QDialog ( this, Qt::Dialog | Qt::WindowStaysOnTopHint );
    groupPanel = panel;
    panel->setObjectName ( "pinGroups" );
    panel->setWindowTitle ( "AstraShot · 贴图分组" );
    panel->setAttribute ( Qt::WA_DeleteOnClose );
    panel->resize ( 580, 492 );
    const bool pinEnabled = !PixProfile::clearedShortcut ( "Pin" );
    new QShortcut (
        pinEnabled ? QKeySequence ( "Ctrl+2" ) : QKeySequence (),
        panel,
        [ this ]
        {
            clipboardPin ();
        }
    );
    panel->setStyleSheet ( QString (
        "QComboBox::drop-down{border:none;width:25px;}"
        "QComboBox QAbstractItemView{background:%1;color:%2;border:1px solid %3;padding:4px;"
        "selection-background-color:%4;selection-color:%5;}"
    )
            .arg (
                Theme::tokens ().cardBg.name (),
                Theme::tokens ().textPrimary.name (),
                Theme::tokens ().borderStrong.name ( QColor::HexArgb ),
                Theme::tokens ().accentSoft.name ( QColor::HexArgb ),
                Theme::tokens ().accent.name ()
            ) );
    auto col = new QVBoxLayout ( panel );
    col->setContentsMargins ( 20, 18, 20, 18 );
    col->setSpacing ( 12 );
    auto header = new QHBoxLayout;
    header->addWidget ( label ( "贴图分组", "title" ) );
    header->addStretch ();
    auto exit = button (
        "退出全部穿透",
        Back,
        "",
        [ this ]
        {
            exitPassing ();
        }
    );
    header->addWidget ( exit );
    auto create = button (
        "新建分组",
        Plus,
        "",
        []
        {
        }
    );
    header->addWidget ( create );
    col->addLayout ( header );
    auto line   = new QHBoxLayout;
    auto source = new GroupChoice;
    source->setObjectName ( "groupSource" );
    source->setMinimumContentsLength ( 9 );
    source->setSizeAdjustPolicy ( QComboBox::AdjustToMinimumContentsLengthWithIcon );
    source->setAccessibleName ( "切换贴图组" );
    line->addWidget ( source, 1 );
    auto edit = actionButton (
        Pen,
        "更改组名和颜色",
        []
        {
        }
    );
    auto remove = actionButton (
        Trash,
        "删除空组",
        [ this ]
        {
            if ( !group || !currentPins ().isEmpty () || lastClosed () >= 0 )
                return;
            groups.remove ( group );
            chooseGroup ( 0 );
        }
    );
    auto freeze = button (
        "锁定本组",
        Lock,
        "",
        [ this ]
        {
            groups[ group ].locked = !groups[ group ].locked;
            updateGroup ();
        }
    );
    line->addWidget ( edit );
    line->addWidget ( remove );
    line->addWidget ( freeze );
    col->addLayout ( line );
    auto status  = new QHBoxLayout;
    auto count   = label ( "", "section" );
    auto restore = button (
        PixProfile::clearedShortcut ( "Restore last closed" ) ? "恢复上一张" : "恢复上一张  Ctrl+3",
        Undo,
        "",
        [ this ]
        {
            restorePin ();
        }
    );
    restore->setStyleSheet ( "padding:5px 9px;font-size:13px;" );
    status->addWidget ( count );
    status->addStretch ();
    status->addWidget ( restore );
    col->addLayout ( status );
    auto list = new QListWidget;
    list->setIconSize ( { 58, 40 } );
    list->setSpacing ( 2 );
    list->setSelectionMode ( QAbstractItemView::NoSelection );
    list->setAccessibleName ( "勾选要移动的贴图" );
    list->setStyleSheet ( QString (
        "QListWidget{border:1px solid %1;background:%2;color:%3;border-radius:10px;padding:4px;}"
        "QListWidget::item{padding:6px;border-radius:6px;}"
        "QListWidget::item:hover{background:%4;}"
        "QListWidget::indicator{width:16px;height:16px;}"
    )
            .arg (
                Theme::tokens ().border.name ( QColor::HexArgb ),
                Theme::tokens ().cardBg.name (),
                Theme::tokens ().textPrimary.name (),
                Theme::tokens ().hoverBg.name ()
            ) );
    col->addWidget ( list, 1 );
    auto empty = label ( pinEnabled ? "本组还没有贴图。用 Ctrl+2 贴出剪贴板内容。" : "本组还没有贴图。", "muted" );
    empty->setAlignment ( Qt::AlignCenter );
    col->addWidget ( empty, 1 );
    auto actions = new QHBoxLayout;
    auto checked = label ( "", "muted" );
    actions->addWidget ( checked );
    auto dest = new GroupChoice;
    dest->setObjectName ( "groupTarget" );
    dest->setAccessibleName ( "移到其他分组" );
    dest->setMinimumContentsLength ( 10 );
    dest->setSizeAdjustPolicy ( QComboBox::AdjustToMinimumContentsLengthWithIcon );
    actions->addWidget ( dest, 1 );
    auto move = button (
        "移动所选",
        Pin,
        "primary",
        []
        {
        }
    );
    actions->addWidget ( move );
    col->addLayout ( actions );
    col->addWidget ( label ( "锁定的贴图需先解锁。实时窗口贴图切组后无法恢复，按 P 可先转为图片。", "hint" ) );
    auto selectedPins = [ this, list ]
    {
        QList<QPointer<PinWindow>> result;
        for ( int i = 0; i < list->count (); ++i )
        {
            auto item = list->item ( i );
            if ( item->checkState () != Qt::Checked )
                continue;
            auto w = item->data ( Qt::UserRole ).value<PinWindow*> ();
            if ( w && pins.contains ( w ) && w->groupId () == group && !w->isLocked () )
                result << w;
        }
        return result;
    };
    auto recount = [ selectedPins, checked, move, dest ]
    {
        const int n = int ( selectedPins ().size () );
        checked->setText ( QString ( "已选 %1 张" ).arg ( n ) );
        move->setEnabled ( n > 0 );
        dest->setEnabled ( n > 0 );
    };
    connect ( list, &QListWidget::itemChanged, panel, recount );
    auto refresh = [ =, this ]
    {
        auto           selection = selectedPins ();
        auto           target    = dest->currentData ();
        QSignalBlocker a ( source ), b ( list );
        source->clear ();
        dest->clear ();
        for ( auto it = groups.cbegin (); it != groups.cend (); ++it )
        {
            source->addItem ( dot ( it->color ), it->name, it.key () );
            if ( it.key () != group )
                dest->addItem ( dot ( it->color ), it->name, it.key () );
        }
        source->setCurrentIndex ( source->findData ( group ) );
        dest->addItem ( glyph ( Plus ), "新建分组并移入…", -1 );
        dest->setCurrentIndex ( qMax ( 0, dest->findData ( target ) ) );
        const auto active = currentPins ();
        list->clear ();
        int i = 0;
        for ( auto w : active )
        {
            ++i;
            auto name = w->caption ().isEmpty () ? QString ( "贴图 %1" ).arg ( i ) : w->caption ();
            if ( w->isLocked () )
                name += "    ·    已锁定";
            if ( w->isThumbnail () )
                name += "    ·    缩略图";
            if ( !w->isVisible () )
                name += "    ·    已隐藏";
            auto item = new QListWidgetItem ( w->previewIcon (), name, list );
            item->setData ( Qt::UserRole, QVariant::fromValue ( w ) );
            item->setCheckState ( selection.contains ( w ) ? Qt::Checked : Qt::Unchecked );
            if ( w->isLocked () )
                item->setFlags ( Qt::NoItemFlags );
        }
        const auto hidden = std::count_if (
            recentlyClosed.cbegin (),
            recentlyClosed.cend (),
            [ this ] ( auto& item )
            {
                return item.group == group;
            }
        );
        count->setText ( QString ( "%1 张贴图    ·    %2 张已关闭" ).arg ( i ).arg ( hidden ) );
        list->setVisible ( i > 0 );
        empty->setVisible ( !i );
        remove->setEnabled ( group != 0 && !i && !hidden );
        auto locked = groups[ group ].locked;
        freeze->setText ( locked ? "解锁本组" : "锁定本组" );
        freeze->setIcon ( glyph ( locked ? Unlock : Lock ) );
        restore->setEnabled ( hidden > 0 );
        exit->setVisible (
            std::any_of (
                pins.cbegin (),
                pins.cend (),
                [] ( auto w )
                {
                    return w && w->passesInput ();
                }
            )
        );
        recount ();
    };
    connect ( this, &Studio::groupsChanged, panel, refresh );
    connect (
        source,
        &QComboBox::activated,
        panel,
        [ this, source ] ( int i )
        {
            chooseGroup ( source->itemData ( i ).toInt () );
        }
    );
    auto transfer = [ this, list ] ( int id, const QList<QPointer<PinWindow>>& windows, bool activate )
    {
        if ( !groups.contains ( id ) )
            return;
        const auto&    g = groups[ id ];
        QSignalBlocker blocker ( list );
        list->clear ();
        for ( auto w : windows )
            if ( w && pins.contains ( w ) && w->groupId () == group && !w->isLocked () )
            {
                w->stopPassing ();
                w->assignGroup ( id, g.name, g.color, g.locked );
                if ( !activate )
                    w->hide ();
            }
        if ( activate )
            chooseGroup ( id );
        else
            updateGroup ();
    };
    auto configure = [ this, panel, transfer ] ( bool editing, QList<QPointer<PinWindow>> moving = {} )
    {
        auto form = new QDialog ( panel );
        form->setObjectName ( "groupEdit" );
        form->setAttribute ( Qt::WA_DeleteOnClose );
        form->setWindowTitle ( editing ? "编辑贴图组" : "新建贴图组" );
        auto body = new QVBoxLayout ( form );
        body->setContentsMargins ( 20, 20, 20, 20 );
        body->setSpacing ( 12 );
        body->addWidget ( label ( editing ? "更改组名和颜色" : "新建贴图组", "section" ) );
        auto name = new QLineEdit;
        name->setPlaceholderText ( "分组名称" );
        name->setMaxLength ( 30 );
        if ( editing )
            name->setText ( groups[ group ].name );
        body->addWidget ( name );
        auto swatches = new QHBoxLayout;
        swatches->setSpacing ( 11 );
        auto       buttons = new QButtonGroup ( form );
        const auto color = editing ? groups[ group ].color.name () : groupColors.at ( nextGroup % groupColors.size () );
        for ( int i = 0; i < groupColors.size (); ++i )
        {
            auto choice = new QPushButton;
            choice->setCheckable ( true );
            choice->setFixedSize ( 32, 32 );
            choice->setCursor ( Qt::PointingHandCursor );
            choice->setAutoDefault ( false );
            choice->setToolTip ( groupColors.at ( i ) );
            choice->setAccessibleName ( groupColors.at ( i ) );
            choice->setStyleSheet (
                "QPushButton{padding:0;border-radius:16px;background:" + groupColors.at ( i )
                + ";border:none;}"
                  "QPushButton:checked{color:white;font-weight:700;}"
            );
            buttons->addButton ( choice, i );
            swatches->addWidget ( choice );
            choice->setIconSize ( { 19, 19 } );
            connect (
                choice,
                &QPushButton::toggled,
                choice,
                [ choice ] ( bool on )
                {
                    choice->setIcon ( on ? glyph ( Check, Qt::white ) : QIcon () );
                }
            );
            choice->setChecked ( color == groupColors.at ( i ) );
        }
        body->addLayout ( swatches );
        auto activate = new QCheckBox ( "切换到新组", form );
        activate->setObjectName ( "switchToNewGroup" );
        activate->setVisible ( !editing );
        body->addWidget ( activate );
        auto warning = label ( "", "hint" );
        warning->hide ();
        body->addWidget ( warning );
        auto save = button (
            editing             ? "保存更改"
            : moving.isEmpty () ? "创建"
                                : "创建并移入",
            Check,
            "primary",
            []
            {
            }
        );
        save->setDefault ( true );
        body->addWidget ( save );
        const int original = group;
        connect (
            save,
            &QPushButton::clicked,
            form,
            [ =, this ]
            {
                const auto caption = name->text ().simplified ();
                if ( caption.isEmpty () )
                {
                    warning->setText ( "请输入分组名称。" );
                    warning->show ();
                    return;
                }
                if ( original != group || buttons->checkedId () < 0 )
                {
                    form->reject ();
                    return;
                }
                for ( auto it = groups.cbegin (); it != groups.cend (); ++it )
                {
                    if ( ( !editing || it.key () != original ) && it->name == caption )
                    {
                        warning->setText ( "这个分组名称已经使用。" );
                        warning->show ();
                        return;
                    }
                }
                if ( !activate->isChecked ()
                     && std::any_of (
                         moving.cbegin (),
                         moving.cend (),
                         [] ( auto w )
                         {
                             return w && w->isLive ();
                         }
                     ) )
                {
                    warning->setText ( "移动实时窗口贴图时，请同时切换到新组。" );
                    warning->show ();
                    return;
                }
                const int id       = editing ? group : nextGroup++;
                groups[ id ].name  = caption;
                groups[ id ].color = QColor ( groupColors.at ( buttons->checkedId () ) );
                if ( editing )
                    updateGroup ();
                else
                    transfer ( id, moving, activate->isChecked () );
                form->accept ();
            }
        );
        form->open ();
        name->setFocus ();
    };
    connect (
        create,
        &QPushButton::clicked,
        panel,
        [ configure ]
        {
            configure ( false );
        }
    );
    connect (
        edit,
        &QPushButton::clicked,
        panel,
        [ configure ]
        {
            configure ( true );
        }
    );
    connect (
        move,
        &QPushButton::clicked,
        panel,
        [ = ]
        {
            auto items = selectedPins ();
            if ( items.isEmpty () )
                return;
            const int target = dest->currentData ().toInt ();
            if ( target < 0 )
                configure ( false, items );
            else
                transfer ( target, items, true );
        }
    );
    connect (
        panel,
        &QDialog::finished,
        this,
        [ this ]
        {
            groupPanel        = nullptr;
            const auto active = currentPins ();
            if ( !tray && !isVisible ()
                 && std::none_of (
                     active.cbegin (),
                     active.cend (),
                     [] ( auto w )
                     {
                         return w->isVisible ();
                     }
                 ) )
                showHome ();
        }
    );
    refresh ();
    if ( moveToNew )
    {
        QList<QPointer<PinWindow>> chosen;
        for ( auto item : selectedPinsFor ( selected ) )
            if ( !item->isLocked () )
                chosen.append ( item );
        configure ( false, chosen );
        auto form = panel->findChild<QDialog*> ( "groupEdit" );
        connect ( form, &QDialog::finished, panel, &QDialog::reject );
        return;
    }
    if ( selected && !selected->isLocked () )
        for ( int i = 0; i < list->count (); ++i )
            if ( list->item ( i )->data ( Qt::UserRole ).value<PinWindow*> () == selected )
                list->item ( i )->setCheckState ( Qt::Checked );
    panel->show ();
    panel->raise ();
    panel->activateWindow ();
}

QList<PinWindow*> Studio::selectedPinsFor ( PinWindow* pin ) const
{
    QList<PinWindow*> result;
    if ( pin && pin->isSelectedPin () )
        for ( auto p : currentPins () )
            if ( p->isSelectedPin () && p->isVisible () )
                result << p;
    if ( result.isEmpty () && pin )
        result << pin;
    return result;
}

void Studio::connectSelection ( PinWindow* w )
{
    lastPin = w;
    connect (
        w,
        &PinWindow::newGroup,
        this,
        [ this, w ]
        {
            groupManager ( w, true );
        }
    );
    connect (
        w,
        &PinWindow::choosePins,
        this,
        [ this, w ] ( bool all, bool control )
        {
            if ( all )
            {
                for ( auto p : currentPins () )
                    p->selectPin ( p->isVisible () );
            }
            else if ( control )
            {
                if ( lastPin && lastPin != w && lastPin->groupId () == group && lastPin->isVisible () )
                {
                    const auto active = currentPins ();
                    if ( std::none_of (
                             active.begin (),
                             active.end (),
                             [] ( auto p )
                             {
                                 return p->isSelectedPin ();
                             }
                         ) )
                        lastPin->selectPin ( true );
                }
                w->selectPin ( !w->isSelectedPin () );
            }
            else if ( !w->isSelectedPin () )
                for ( auto p : currentPins () )
                    p->selectPin ( false );
            lastPin = w;
        }
    );
    connect (
        w,
        &PinWindow::moveSelection,
        this,
        [ this, w ] ( QPoint delta )
        {
            for ( auto p : selectedPinsFor ( w ) )
                if ( !p->isLocked () )
                    p->move ( p->pos () + delta );
        }
    );
    connect (
        w,
        &PinWindow::hideSelection,
        this,
        [ this, w ]
        {
            for ( auto p : selectedPinsFor ( w ) )
            {
                p->stopPassing ();
                p->selectPin ( false );
                p->hide ();
            }
            const auto list = currentPins ();
            if ( !tray && !isVisible ()
                 && std::none_of (
                     list.cbegin (),
                     list.cend (),
                     [] ( auto p )
                     {
                         return p->isVisible ();
                     }
                 ) )
                showHome ();
            emit groupsChanged ();
        }
    );
}
