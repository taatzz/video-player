#include "control.h"

#include <Fluent/FluentLabel.h>
#include <Fluent/FluentTheme.h>
#include <QEvent>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QLinearGradient>
#include <QFrame>
#include <QStyle>
#include <QSignalBlocker>
#include <QHBoxLayout>
#include <QPainter>
#include <QPixmap>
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

QPixmap tintedPixmap(const QString& path, const QColor& color)
{
    QPixmap pixmap(path);
    if (pixmap.isNull())
        return pixmap;

    QPainter painter(&pixmap);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(pixmap.rect(), color);
    painter.end();
    return pixmap;
}

// 为 Normal / Hover(Active) / Disabled 分别提供不同颜色的图标，
// QSS 只能改按钮背景和文字颜色，图标颜色在这里统一指定。
QIcon makeStateIcon(const QString& path,
                    const QColor& normalColor,
                    const QColor& activeColor,
                    const QColor& disabledColor)
{
    QIcon icon;
    icon.addPixmap(tintedPixmap(path, normalColor), QIcon::Normal, QIcon::Off);
    icon.addPixmap(tintedPixmap(path, activeColor), QIcon::Active, QIcon::Off);
    icon.addPixmap(tintedPixmap(path, disabledColor), QIcon::Disabled, QIcon::Off);
    return icon;
}

QIcon normalToolIcon(const QString& path)
{
    return makeStateIcon(path, QColor(QStringLiteral("#2D3A4F")),
                         QColor(QStringLiteral("#0F5CC0")),
                         QColor(QStringLiteral("#9BA6B5")));
}

} // namespace

Control::Control(QWidget* parent) : Fluent::FluentWidget(parent)
{
    // 背景由 paintEvent 绘制柔和渐变，背景角色设为透明避免基类纯色覆盖
    setBackgroundRole(Fluent::FluentWidget::BackgroundRole::Transparent);
    setFixedHeight(96);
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
    time_layout->setContentsMargins(24, 6, 24, 0);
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
    // 纯图标圆形按钮：外观/尺寸由 QSS（buttonShape="circle"）统一控制，
    // 图标尺寸与按钮直径匹配；按钮内不显示文字，说明放在 tooltip 中。
    // 图标尺寸集中在这里调整：普通圆钮 40px 配 22px 图标，主播放圆钮 44px 配 24px 图标
    const QSize normalIconSize(22, 22);
    const QSize playIconSize(24, 24);

    auto createButton = [this](const QString& tip, const QString& objectName,
                               const char* type, const QString& iconPath, const QSize& iconSize) {
        auto* button = new QPushButton(this);
        button->setObjectName(objectName);
        button->setProperty("buttonType", QString::fromLatin1(type));
        button->setProperty("buttonShape", QStringLiteral("circle"));
        button->setCursor(Qt::PointingHandCursor);
        button->setText(QString());
        button->setIcon(normalToolIcon(iconPath));
        button->setIconSize(iconSize);
        button->setToolTip(tip);
        button->setFocusPolicy(Qt::NoFocus);
        return button;
    };

    // 主播放为强调色；其余按钮统一用白底次按钮，禁用时有明显灰底+浅灰图标区分
    m_play_button = createButton(QStringLiteral("播放"), QStringLiteral("playButton"),
                                 "primary", QStringLiteral(":/resources/icons/play.svg"), playIconSize);
    m_prev_button = createButton(QStringLiteral("上一个"), QStringLiteral("prevButton"),
                                 "secondary", QStringLiteral(":/resources/icons/prev.svg"), normalIconSize);
    m_next_button = createButton(QStringLiteral("下一个"), QStringLiteral("nextButton"),
                                 "secondary", QStringLiteral(":/resources/icons/next.svg"), normalIconSize);
    m_files_button = createButton(QStringLiteral("文件列表"), QStringLiteral("filesButton"),
                                  "secondary", QStringLiteral(":/resources/icons/list.svg"), normalIconSize);
    m_volume_button = createButton(QStringLiteral("音量"), QStringLiteral("volumeButton"),
                                   "secondary", QStringLiteral(":/resources/icons/volume.svg"), normalIconSize);
    m_fullscreen_button = createButton(QStringLiteral("全屏"), QStringLiteral("fullscreenButton"),
                                       "secondary", QStringLiteral(":/resources/icons/full.svg"), normalIconSize);

    // 左侧文件按钮、居中播放传输组、右侧音量/全屏组；左右等宽容器保证中间组严格居中
    auto control_widget = new QWidget(this);
    control_widget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto layout = new QHBoxLayout(control_widget);
    layout->setContentsMargins(24, 4, 24, 10);
    layout->setSpacing(0);
    layout->setAlignment(Qt::AlignVCenter);

    auto left_group = new QWidget(control_widget);
    left_group->setFixedWidth(96);
    auto left_layout = new QHBoxLayout(left_group);
    left_layout->setContentsMargins(0, 0, 0, 0);
    left_layout->setSpacing(0);
    left_layout->addWidget(m_files_button);
    left_layout->addStretch(1);

    auto transport_group = new QWidget(control_widget);
    auto transport_layout = new QHBoxLayout(transport_group);
    transport_layout->setContentsMargins(0, 0, 0, 0);
    transport_layout->setSpacing(10);
    transport_layout->addWidget(m_prev_button);
    transport_layout->addWidget(m_play_button);
    transport_layout->addWidget(m_next_button);

    auto right_group = new QWidget(control_widget);
    right_group->setFixedWidth(96);
    auto right_layout = new QHBoxLayout(right_group);
    right_layout->setContentsMargins(0, 0, 0, 0);
    right_layout->setSpacing(8);
    right_layout->addStretch(1);
    right_layout->addWidget(m_volume_button);
    right_layout->addWidget(m_fullscreen_button);

    layout->addWidget(left_group);
    layout->addStretch(1);
    layout->addWidget(transport_group);
    layout->addStretch(1);
    layout->addWidget(right_group);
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
    if (state == PlaybackState::Idle)
        m_seekPending = false;
    m_time_slider->setEnabled(state != PlaybackState::Idle);

    m_play_button->setText(QString());
    switch (state) {
    case PlaybackState::Playing:
        m_play_button->setEnabled(true);
        m_play_button->setToolTip(QStringLiteral("暂停"));
        m_play_button->setIcon(makeStateIcon(QStringLiteral(":/resources/icons/pause.svg"),
                                            Qt::white, Qt::white, QColor(QStringLiteral("#8F9AA9"))));
        break;
    case PlaybackState::Paused:
        m_play_button->setEnabled(true);
        m_play_button->setToolTip(QStringLiteral("播放"));
        m_play_button->setIcon(makeStateIcon(QStringLiteral(":/resources/icons/play.svg"),
                                            Qt::white, Qt::white, QColor(QStringLiteral("#8F9AA9"))));
        break;
    case PlaybackState::Idle:
    default:
        m_play_button->setEnabled(false);
        m_play_button->setToolTip(QStringLiteral("播放"));
        m_play_button->setIcon(makeStateIcon(QStringLiteral(":/resources/icons/play.svg"),
                                            Qt::white, Qt::white, QColor(QStringLiteral("#8F9AA9"))));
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
    if (m_duration <= 0.0)
        m_seekPending = false;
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

    // seek 发出后，播放器需要一点时间处理命令并重新定位；
    // 这期间轮询上来的还是旧位置，直接忽略，避免进度条先跳回旧位置再跳回目标位置。
    if (m_seekPending) {
        const bool reached = qAbs(time - m_pendingSeekTarget) <= 0.8;
        // 暂停状态下播放器通常要等到恢复播放才真正执行 seek，此时不能超时回退
        const bool timedOut = (m_state != PlaybackState::Paused)
                           && (m_seekTimer.elapsed() > 1500);
        if (!reached && !timedOut)
            return;
        m_seekPending = false;
    }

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
                const double target = m_time_slider->value() / 1000.0;
                m_time = target;
                beginPendingSeek(target);
                updateTimeLabel();
                emit seekRequested(target);
            }
        }
    }
    return Fluent::FluentWidget::eventFilter(watched, event);
}

void Control::beginPendingSeek(double target)
{
    m_seekPending = true;
    m_pendingSeekTarget = target;
    m_seekTimer.restart();
}

void Control::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event)
    // 左右浅蓝、中间白色的对称水平渐变，视觉重心落在中间的播放控制组上
    QLinearGradient gradient(0, 0, width(), 0);
    gradient.setColorAt(0.0, QColor(QStringLiteral("#E9F2FF")));
    gradient.setColorAt(0.5, QColor(QStringLiteral("#FFFFFF")));
    gradient.setColorAt(1.0, QColor(QStringLiteral("#E9F2FF")));

    QPainter p(this);
    p.setPen(Qt::NoPen);
    p.setBrush(gradient);
    p.drawRect(rect());
}

void Control::updateSplitLineColor()
{
    m_split_line->setStyleSheet(QStringLiteral("background-color: #DCE6F4;"));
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
            beginPendingSeek(m_time);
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
