#include "SeasonsColumnDelegate.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QWidget>

#include "model/CreatorSearchKeywords.h"

namespace {

class SeasonsEditorWidget : public QWidget
{
public:
    explicit SeasonsEditorWidget(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setAutoFillBackground(true);
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(4, 0, 4, 0);
        layout->setSpacing(6);
        for (const QString &season : CreatorSearchKeywords::SEASONS)
        {
            auto *cb = new QCheckBox(season, this);
            cb->setFocusPolicy(Qt::StrongFocus);
            layout->addWidget(cb);
            m_boxes.append(cb);
        }
        layout->addStretch(1);
    }

    QList<QCheckBox *> boxes() const { return m_boxes; }

    void setSelectedSeasons(const QStringList &seasons)
    {
        for (QCheckBox *cb : m_boxes)
        {
            const QSignalBlocker blocker(cb);
            cb->setChecked(seasons.contains(cb->text(), Qt::CaseInsensitive));
        }
    }

    QStringList selectedSeasons() const
    {
        QStringList out;
        for (QCheckBox *cb : m_boxes)
        {
            if (cb->isChecked())
            {
                out << cb->text();
            }
        }
        return out;
    }

private:
    QList<QCheckBox *> m_boxes;
};

} // namespace

SeasonsColumnDelegate::SeasonsColumnDelegate(int seasonsColumn, QObject *parent)
    : QStyledItemDelegate(parent)
    , m_seasonsColumn(seasonsColumn)
{
}

QWidget *SeasonsColumnDelegate::createEditor(QWidget *parent,
                                             const QStyleOptionViewItem &option,
                                             const QModelIndex &index) const
{
    if (index.column() != m_seasonsColumn)
    {
        return QStyledItemDelegate::createEditor(parent, option, index);
    }
    auto *editor = new SeasonsEditorWidget(parent);
    for (QCheckBox *cb : editor->boxes())
    {
        connect(cb, &QCheckBox::toggled, this, [this, editor](bool) {
            emit const_cast<SeasonsColumnDelegate *>(this)->commitData(editor);
        });
    }
    return editor;
}

void SeasonsColumnDelegate::setEditorData(QWidget *editor, const QModelIndex &index) const
{
    if (auto *se = dynamic_cast<SeasonsEditorWidget *>(editor))
    {
        se->setSelectedSeasons(index.data(CreatorSearchKeywords::RoleSeasonsList).toStringList());
        return;
    }
    QStyledItemDelegate::setEditorData(editor, index);
}

void SeasonsColumnDelegate::setModelData(QWidget *editor,
                                         QAbstractItemModel *model,
                                         const QModelIndex &index) const
{
    if (auto *se = dynamic_cast<SeasonsEditorWidget *>(editor))
    {
        model->setData(index, se->selectedSeasons(), Qt::EditRole);
        return;
    }
    QStyledItemDelegate::setModelData(editor, model, index);
}

void SeasonsColumnDelegate::updateEditorGeometry(QWidget *editor,
                                                 const QStyleOptionViewItem &option,
                                                 const QModelIndex &index) const
{
    if (index.column() == m_seasonsColumn)
    {
        editor->setGeometry(option.rect);
        return;
    }
    QStyledItemDelegate::updateEditorGeometry(editor, option, index);
}

QSize SeasonsColumnDelegate::sizeHint(const QStyleOptionViewItem &option,
                                      const QModelIndex &index) const
{
    QSize s = QStyledItemDelegate::sizeHint(option, index);
    if (index.column() == m_seasonsColumn)
    {
        s.setHeight(qMax(s.height(), 28));
    }
    return s;
}
