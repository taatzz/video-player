#pragma once
#include <QWidget>
#include <qtmetamacros.h>

#include "volumedialog.h"

#include "Fluent/FluentWidget.h"
#include "Fluent/FluentFlyout.h"
#include "Fluent/FluentButton.h"

class QFrame;

class Control : public Fluent::FluentWidget
{
    Q_OBJECT

public:
    Control(QWidget* parent = nullptr);
    ~Control();

    int volume() const { return m_volume; }

signals:
    void playButtonClicked(bool);

private:
    void initSingalSlots();
    void updateSplitLineColor();

private:
    VolumeDialog* m_volume_dialog = nullptr;
    Fluent::FluentFlyout* m_volume_flyout = nullptr;
    Fluent::FluentButton* m_volume_button = nullptr;
    Fluent::FluentButton* m_play_button = nullptr;
    Fluent::FluentButton* m_files_button = nullptr;
    QFrame* m_split_line = nullptr;
    int m_volume = 50;
    bool m_is_playing = true;
};