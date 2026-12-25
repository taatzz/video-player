#include "control.h"

#include <Fluent/FluentLabel.h>
#include <Fluent/FluentTheme.h>
#include <QEvent>
#include <QMouseEvent>
#include <QFrame>
#include <QStyle>
#include <QSignalBlocker>
#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>
#include <qboxlayout.h>
#include <qlayout.h>
#include <qstyle.h>

namespace {

QString formatTime(double seconds)
{
    if (!(seconds > 0.0))
        seconds = 0.0;
    const int total = static_cast<int>(seconds + 0.0001);
    const int h = total / 3600;
    const int m = (total % 3600) / 60;
    const int s = total % 60;
    if (h > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(h)
            .arg(m, 2, 10, QLatin1Char('0'))
            .arg(s, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2")
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'));
}

} // namespace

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

    QHBoxLayout* time_layout = new QHBoxLayout();
    time_layout->setContentsMargins(20, 4, 20, 0);
    time_layout->setSpacing(12);
    m_time_slider = new Fluent::FluentSlider(Qt::Horizontal, this);
    m_time_slider->setRange(0, 0);
    m_time_slider->setSingleStep(1000);
    m_time_slider->installEventFilter(this);
    m_time_label = new Fluent::FluentLabel(QStringLiteral("00:00 / 00:00"), this);
    m_time_label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_time_label->setMinimumWidth(110);
    time_layout->addWidget(m_time_slider, 1);
    time_layout->addWidget(m_time_label);
    root_layout->addLayout(time_layout);
    
    m_files_flyout = new Fluent::FluentFlyout(this);
    m_files_dialog = new FilesDialog(this);
    m_files_flyout->setContentWidget(m_files_dialog);
    m_files_flyout->setContentMargins(QMargins(12, 12, 12, 12));
    m_volume_dialog = new VolumeDialog(m_volume, this);
    m_volume_flyout = new Fluent::FluentFlyout(this);
    m_volume_flyout->setContentWidget(m_volume_dialog);
    m_volume_flyout->setContentMargins(QMargins(12, 12, 12, 12));
    // 通用按钮：样式统一由 styles/buttons.qss 控制，通过 buttonType 动态属性选择语义类型，
    // objectName 用于个别按钮的微调；样式文件热更新后自动重新应用。
    auto createButton = [this](const QString& text, const QString& objectName, const char* type) {
        auto* button = new QPushButton(text, this);
        button->setObjectName(objectName);
        button->setProperty("buttonType", QString::fromLatin1(type));
        button->setCursor(Qt::PointingHandCursor);
        button->setIconSize(QSize(16, 16));
        button->setFocusPolicy(Qt::NoFocus);
        return button;
    };
    m_play_button = createButton(QStringLiteral("播放"), QStringLiteral("playButton"), "primary");
    m_prev_button = createButton(QStringLiteral("上一个"), QStringLiteral("prevButton"), "secondary");
    m_next_button = createButton(QStringLiteral("下一个"), QStringLiteral("nextButton"), "secondary");
    m_files_button = createButton(QStringLiteral("文件列表"), QStringLiteral("filesButton"), "secondary");
    m_volume_button = createButton(QStringLiteral("音量"), QStringLiteral("volumeButton"), "primary");
    m_fullscreen_button = createButton(QStringLiteral("全屏"), QStringLiteral("fullscreenButton"), "secondary");
    m_files_button->setIcon(QIcon(":/resources/icons/list.svg"));
    m_volume_button->setIcon(QIcon(":/resources/icons/volume.svg"));
    m_prev_button->setIcon(QIcon(":/resources/icons/prev.svg"));
    m_next_button->setIcon(QIcon(":/resources/icons/next.svg"));

    // 用普通 QWidget 承载按钮行，避免 FluentWidget 默认的 WindowBackground 覆盖控制栏底色
    auto control_widget = new QWidget(this);
    control_widget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto layout = new QHBoxLayout(control_widget);
    layout->setContentsMargins(20, 0, 20, 0);
    layout->setSpacing(16);
    
    layout->addWidget(m_files_button);
    layout->addStretch(1);
    layout->addWidget(m_prev_button);
    layout->addWidget(m_play_button);
    layout->addWidget(m_next_button);
    layout->addStretch(1);
    layout->addWidget(m_volume_button);
    layout->addWidget(m_fullscreen_button);
    root_layout->addWidget(control_widget, 1);
 
    updateSplitLineColor();

    // 初始没有加载视频：播放按钮禁用并显示“播放”
    setPlaybackState(PlaybackState::Idle);

    initSingalSlots();
}

Control::~Control()
{
    
}

void Control::setVolume(int volume)
{
    m_volume = volume;
    m_volume_dialog->setVolume(volume);
}

void Control::setFilesList(const QStringList& files_list)
{
    m_files_dialog->setFilesList(files_list);
}

void Control::setPlaybackState(PlaybackState state)
{
    m_state = state;
    m_time_slider->setEnabled(state != PlaybackState::Idle);

    switch (state) {
    case PlaybackState::Playing:
        m_play_button->setEnabled(true);
        m_play_button->setText(QStringLiteral("暂停"));
        m_play_button->setIcon(QIcon(":/resources/icons/pause.svg"));
        break;
    case PlaybackState::Paused:
        m_play_button->setEnabled(true);
        m_play_button->setText(QStringLiteral("播放"));
        m_play_button->setIcon(QIcon(":/resources/icons/play.svg"));
        break;
    case PlaybackState::Idle:
    default:
        m_play_button->setEnabled(false);
        m_play_button->setText(QStringLiteral("播放"));
        m_play_button->setIcon(QIcon(":/resources/icons/play.svg"));
        break;
    }
}

void Control::setPrevEnable(bool enable)
{
    m_prev_button->setEnabled(enable);
}

void Control::setNextEnable(bool enable)
{
    m_next_button->setEnabled(enable);
}

void Control::setFilesEnable(bool enable)
{
    m_files_button->setEnabled(enable);
}

void Control::setVolumeEnable(bool enable)
{
    m_volume_button->setEnabled(enable);
}

void Control::setDuration(double duration)
{
    m_duration = duration > 0.0 ? duration : 0.0;
    if (m_time > m_duration)
        m_time = m_duration;

    const int max_ms = static_cast<int>(m_duration * 1000.0);
    // 不能用 QSignalBlocker：FluentSlider 的滑块位置是监听自己的 valueChanged 更新的，
    // 屏蔽信号会导致数值变了但滑块不动。这里改用标志位避免回环。
    m_updating = true;
    m_time_slider->setRange(0, max_ms);
    m_time_slider->setValue(static_cast<int>(m_time * 1000.0));
    m_updating = false;
    updateTimeLabel();
}

void Control::setTime(double time)
{
    if (m_seeking || m_time_slider->isSliderDown())
        return; // 用户正在操作进度条时不覆盖

    m_time = time < 0.0 ? 0.0 : (m_duration > 0.0 && time > m_duration ? m_duration : time);

    const int ms = static_cast<int>(m_time * 1000.0);
    if (m_time_slider->value() != ms) {
        m_updating = true;
        m_time_slider->setValue(ms);
        m_updating = false;
    }
    updateTimeLabel();
}

void Control::nextFile()
{
    m_files_dialog->setCurentFile(1);
}

void Control::prevFile()
{
    m_files_dialog->setCurentFile(-1);
}

void Control::updateTimeLabel()
{
    const QString text = formatTime(m_time) + QStringLiteral(" / ") + formatTime(m_duration);
    if (m_time_label->text() != text)
        m_time_label->setText(text);
}

bool Control::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_time_slider) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton)
                m_seeking = true;
        } else if (event->type() == QEvent::MouseButtonRelease) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton && m_seeking) {
                m_seeking = false;
                emit seekRequested(m_time_slider->value() / 1000.0);
            }
        }
    }
    return Fluent::FluentWidget::eventFilter(watched, event);
}

void Control::updateSplitLineColor()
{
    const QColor color = Fluent::ThemeManager::instance().tokens().neutral.stroke;
    m_split_line->setStyleSheet(QStringLiteral("background-color: %1;").arg(color.name()));
}

void Control::initSingalSlots()
{
    // 文件列表按钮点击事件
    connect(m_files_button, &QPushButton::clicked, this, [this]{
        if (m_files_flyout->isVisible()) {
            m_files_flyout->hide();
            return;
        }
        m_files_flyout->showFor(m_files_button, Fluent::FluentFlyout::Placement::Top);
    });
    // 音量按钮点击事件
    connect(m_volume_button, &QPushButton::clicked, this, [this]{
        if (m_volume_flyout->isVisible()) {
            m_volume_flyout->hide();
            return;
        }
        m_volume_dialog->setVolume(m_volume);   // 打开前同步当前值
        m_volume_flyout->showFor(m_volume_button, Fluent::FluentFlyout::Placement::Top);
    });
    // 音量调整
    connect(m_volume_dialog, &VolumeDialog::volumeChanged, this, [this](int volume){
        m_volume = volume;
        emit volumeChanged(m_volume);
    });
    // 静音切换
    connect(m_volume_dialog, &VolumeDialog::mutedChanged, this, [this](bool muted){
        if(muted) m_volume = 0;
        else m_volume = 50;
        emit volumeChanged(m_volume);
    });
    // 播放文件切换
    connect(m_files_dialog, &FilesDialog::currentFileChanged, this, [this](int idx){
        emit fileChanged(idx);
    });
    // 主题切换时同步分隔线颜色
    connect(&Fluent::ThemeManager::instance(), &Fluent::ThemeManager::themeChanged,
            this, [this] { updateSplitLineColor(); });

    // 播放/暂停按钮只负责发出点击事件，具体切到播放还是暂停以及按钮状态
    // 由 MainWindow 根据当前播放状态统一维护
    connect(m_play_button, &QPushButton::clicked, this, [this]{
        emit playButtonClicked();
    });

    // 用户拖动/点击进度条；程序更新进度时 m_updating 为 true，直接忽略，避免回环
    connect(m_time_slider, &QSlider::valueChanged, this, [this](int ms){
        if (m_updating)
            return;
        m_time = ms / 1000.0;
        updateTimeLabel();
        if (!m_seeking) {
            // 键盘方向键等非鼠标拖动方式：直接 seek
            emit seekRequested(m_time);
        }
    });
    // 下一首
    connect(m_next_button, &QPushButton::clicked, this, [this]{
        m_files_dialog->setCurentFile(1);
    });
    // 上一首
    connect(m_prev_button, &QPushButton::clicked, this, [this]{
        m_files_dialog->setCurentFile(-1);
    });
    // 全屏
    connect(m_fullscreen_button, &QPushButton::clicked, this, [this]{
        emit fullscreenRequested();
    });
}
