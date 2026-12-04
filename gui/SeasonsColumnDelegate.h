#ifndef SEASONSCOLUMNDELEGATE_H
#define SEASONSCOLUMNDELEGATE_H

#include <QStyledItemDelegate>

// Inline multi-season checkbox delegate for QTableView cells storing a
// QStringList of optional seasons ("Spring", "Summer", "Autumn", "Winter").
// Clicking the cell reveals 4 compact checkboxes right in the cell and commits
// immediately on every toggle so seasonal tags save effortlessly.
class SeasonsColumnDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    explicit SeasonsColumnDelegate(int seasonsColumn, QObject *parent = nullptr);

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const override;
    void setEditorData(QWidget *editor, const QModelIndex &index) const override;
    void setModelData(QWidget *editor, QAbstractItemModel *model,
                      const QModelIndex &index) const override;
    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option,
                              const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override;

private:
    int m_seasonsColumn = 1;
};

#endif // SEASONSCOLUMNDELEGATE_H
