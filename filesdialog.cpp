#include "filesdialog.h"
#include <Fluent/FluentListView.h>

#include <QFileInfo>
#include <QHelpEvent>
#include <QVBoxLayout>
#include <QEvent>
#include <qstringlistmodel.h>


FilesDialog::FilesDialog(QWidget* parent) : QWidget(parent)
{
    setWindowTitle(QStringLiteral("文件列表"));
    setFixedWidth(260); // 面板宽度（Flyout 会按内容自适应高度）

    auto root_layout = new QVBoxLayout(this);
    root_layout->setContentsMargins(0, 0, 0, 0);
    root_layout->setSpacing(0);

    m_file_view = new Fluent::FluentListView(this);
    // m_file_view->setTextElideMode(Qt::ElideMiddle);
    m_file_view->setGridSize(QSize(260, 30));
    m_file_view->setViewMode(QListView::ListMode);
    m_file_view->setSelectionMode(QAbstractItemView::SingleSelection);
    m_file_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    // 垂直方向：按需显示（内容超出高度才出现）；想一直常驻可改为 Qt::ScrollBarAlwaysOn
    m_file_view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // 水平方向：始终关闭隐藏
    m_file_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // 把默认的“按项滚动”改为“按像素滚动”，垂直拖动会更顺滑
    m_file_view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_file_view->setMinimumHeight(180);
    m_files_model = new FileListModel(m_file_view);
    m_file_view->setModel(m_files_model);

    root_layout->addWidget(m_file_view);

    connect(m_file_view->selectionModel(), &QItemSelectionModel::currentChanged,
        this, [this](const QModelIndex& current, const QModelIndex&) {
            m_curent_index = current.isValid() ? current.row() : -1;
            if (current.isValid()) emit currentFileChanged(m_curent_index);
    });

    setCurrentRow();
}

void FilesDialog::setFilesList(const QStringList& files_list)
{
    m_files_list = files_list;

    // 列表里只显示文件名，完整路径仍保存在 m_files_list 中按行号对应
    QStringList display_names;
    display_names.reserve(files_list.size());
    for (const QString& path : files_list)
        display_names << QFileInfo(path).fileName();

    m_files_model->setStringList(display_names);
    m_curent_index = -1;
}

void FilesDialog::setCurentFile(int index)
{
    m_curent_index += index;
    m_curent_index = m_curent_index < 0 ? 0 : m_curent_index;
    m_curent_index = m_curent_index >= m_files_list.size() ? m_files_list.size() - 1 : m_curent_index;
    setCurrentRow();
    // 不能再手动调用了
    // emit currentFileChanged(m_curent_index);
}

void FilesDialog::setCurrentRow()
{
    int row = m_curent_index;
    if (!m_files_model || row < 0 || row >= m_files_model->rowCount())
        return;

    const QModelIndex index = m_files_model->index(row, 0);
    // 内部会调用currentChanged信号，然后上面的槽函数就会发送信号，再手动发送就会触发两次，从而程序崩溃
    m_file_view->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect);
    m_file_view->scrollTo(index, QAbstractItemView::PositionAtCenter);
}
