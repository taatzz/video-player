#pragma once

#include <QWidget>

namespace Fluent {
class FluentSlider;
class FluentLabel;
class FluentToggleSwitch;
}

class VolumeDialog : public QWidget
{
    Q_OBJECT

public:
    explicit VolumeDialog(int volume, QWidget *parent = nullptr);

    int volume() const;
    void setVolume(int volume);

signals:
    void volumeChanged(int volume);
    void mutedChanged(bool muted);

private:
    void setMuted(bool muted);

    Fluent::FluentSlider *m_slider = nullptr;
    Fluent::FluentLabel *m_valueLabel = nullptr;
    Fluent::FluentToggleSwitch *m_muteSwitch = nullptr;
    int m_lastVolume = 50;
    bool m_muted = false;
};
