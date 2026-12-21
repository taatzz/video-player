#include "volumedialog.h"

#include <Fluent/FluentLabel.h>
#include <Fluent/FluentSlider.h>
#include <Fluent/FluentToggleSwitch.h>

#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QVBoxLayout>

VolumeDialog::VolumeDialog(int volume, QWidget *parent) : QWidget(parent) {
  // 想做成“点外部自动关闭的音量浮层”，改成下面这行：
  // : QDialog(parent, Qt::Popup | Qt::FramelessWindowHint)
    setWindowTitle(QStringLiteral("音量"));
    setFixedWidth(260);               // 面板宽度（Flyout 会按内容自适应高度）

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);   // Flyout 外层默认还有 12px 内边距
    layout->setSpacing(10);

  auto *title = new Fluent::FluentLabel(QStringLiteral("音量"), this);
  title->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 600;"));

  m_slider = new Fluent::FluentSlider(Qt::Horizontal, this);
  m_slider->setRange(0, 100);
  m_slider->setValue(volume);

  m_valueLabel = new Fluent::FluentLabel(this);
  m_valueLabel->setMinimumWidth(48);
  m_valueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

  m_muteSwitch = new Fluent::FluentToggleSwitch(QStringLiteral("静音"), this);
  m_muteSwitch->setChecked(volume == 0);

  auto *row = new QHBoxLayout();
  row->setContentsMargins(0, 0, 0, 0);
  row->addWidget(m_slider, 1);
  row->addWidget(m_valueLabel);

  layout->addWidget(title);
  layout->addLayout(row);
  layout->addWidget(m_muteSwitch);

  m_lastVolume = volume > 0 ? volume : 50;
  m_muted = (volume == 0);
  m_valueLabel->setText(QString::number(volume));

  connect(m_slider, &QSlider::valueChanged, this, [this](int v) {
    m_valueLabel->setText(QString::number(v));
    if (v > 0) {
      m_lastVolume = v;
      if (m_muted) {
        m_muted = false;
        QSignalBlocker blocker(m_muteSwitch); // 防止来回触发
        m_muteSwitch->setChecked(false);
      }
    }
    emit volumeChanged(v);
  });

  connect(m_muteSwitch, &Fluent::FluentToggleSwitch::toggled, this,
          [this](bool muted) { setMuted(muted); });
}

int VolumeDialog::volume() const { return m_slider->value(); }

void VolumeDialog::setVolume(int volume) {
  m_slider->setValue(qBound(0, volume, 100));
}

void VolumeDialog::setMuted(bool muted) {
  m_muted = muted;
  if (muted) {
    if (m_slider->value() > 0)
      m_lastVolume = m_slider->value();
    m_slider->setValue(0); // 触发 valueChanged(0)
  } else {
    m_slider->setValue(m_lastVolume > 0 ? m_lastVolume : 50);
  }
  emit mutedChanged(muted);
}
