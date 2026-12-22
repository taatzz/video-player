#include "control.h"

#include <Fluent/FluentButton.h>
#include <Fluent/FluentTheme.h>
#include <QFrame>
#include <QHBoxLayout>
#include <QVBoxLayout>

Control::Control(QWidget* parent) : Fluent::FluentWidget(parent)
{
    // 控制栏使用 Surface（卡片色），与上方播放区的 WindowBackground 形成层次区分
    setBackgroundRole(Fluent::FluentWidget::BackgroundRole::Surface);
    setFixedHeight(72);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    auto root_layout = new QVBoxLayout(this);
    root_layout->setContentsMargins(0, 0, 0, 0);
    root_layout->setSpacing(0);

    // 顶部 1px 分隔线，横跨整个控制栏，作为播放区与控制区的分界
    m_split_line = new QFrame(this);
    m_split_line->setFixedHeight(1);
    m_split_line->setFrameShape(QFrame::NoFrame);
    m_split_line->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    root_layout->addWidget(m_split_line);

    m_volume_dialog = new VolumeDialog(m_volume, this);
    m_volume_flyout = new Fluent::FluentFlyout(this);
    m_volume_flyout->setContentWidget(m_volume_dialog);
    m_volume_flyout->setContentMargins(QMargins(12, 12, 12, 12));
    m_play_button = new Fluent::FluentButton(QStringLiteral("播放"), this);
    m_files_button = new Fluent::FluentButton(QStringLiteral("文件列表"), this);
    m_volume_button = new Fluent::FluentButton(QStringLiteral("音量"), this);
    m_play_button->setIcon(QIcon(":/resources/icons/play.svg"));
    m_files_button->setIcon(QIcon(":/resources/icons/list.svg"));
    m_volume_button->setIcon(QIcon(":/resources/icons/volume.svg"));
    m_volume_button->setPrimary(true);

    // 用普通 QWidget 承载按钮行，避免 FluentWidget 默认的 WindowBackground 覆盖控制栏底色
    auto control_widget = new QWidget(this);
    control_widget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto layout = new QHBoxLayout(control_widget);
    layout->setContentsMargins(20, 0, 20, 0);
    layout->setSpacing(16);
    layout->addWidget(m_files_button);
    layout->addStretch(1);
    layout->addWidget(m_play_button);
    layout->addStretch(1);
    layout->addWidget(m_volume_button);
    root_layout->addWidget(control_widget, 1);
 
    updateSplitLineColor();

    initSingalSlots();
}

Control::~Control()
{
    
}

void Control::updateSplitLineColor()
{
    const QColor color = Fluent::ThemeManager::instance().tokens().neutral.stroke;
    m_split_line->setStyleSheet(QStringLiteral("background-color: %1;").arg(color.name()));
}

void Control::initSingalSlots()
{
    // 音量按钮点击事件
    connect(m_volume_button, &Fluent::FluentButton::clicked, this, [this]{
        if (m_volume_flyout->isVisible()) {
            m_volume_flyout->hide();
            return;
        }
        m_volume_dialog->setVolume(m_volume);   // 打开前同步当前值
        m_volume_flyout->showFor(m_volume_button, Fluent::FluentFlyout::Placement::Top);
    });
    // 主题切换时同步分隔线颜色
    connect(&Fluent::ThemeManager::instance(), &Fluent::ThemeManager::themeChanged,
            this, [this] { updateSplitLineColor(); });

    connect(m_play_button, &Fluent::FluentButton::clicked, this, [this]{
        emit playButtonClicked(m_is_playing);
        if(m_is_playing) 
        {
            m_play_button->setIcon(QIcon(":/resources/icons/pause.svg"));
            m_is_playing = false;
        }
        else 
        {
            m_is_playing = true;
            m_play_button->setIcon(QIcon(":/resources/icons/play.svg"));
        }
    });
}
