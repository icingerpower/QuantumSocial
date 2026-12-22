#include "AbstractGenerationMethodUi.h"

#include <algorithm>

QMap<QString, AbstractGenerationMethodUi *> &AbstractGenerationMethodUi::getMethodUis()
{
    static QMap<QString, AbstractGenerationMethodUi *> uis;
    return uis;
}

const QMap<QString, AbstractGenerationMethodUi *> &
AbstractGenerationMethodUi::ALL_GENERATION_METHOD_UIS()
{
    return getMethodUis();
}

AbstractGenerationMethod *AbstractGenerationMethodUi::modelMethod() const
{
    return AbstractGenerationMethod::methodById(methodId());
}

int AbstractGenerationMethodUi::sortOrder() const
{
    if (const AbstractGenerationMethod *m = modelMethod())
    {
        return m->sortOrder();
    }
    return 100;
}

QList<AbstractGenerationMethodUi *> AbstractGenerationMethodUi::orderedMethods()
{
    QList<AbstractGenerationMethodUi *> list = getMethodUis().values();
    std::sort(list.begin(), list.end(),
              [](const AbstractGenerationMethodUi *a, const AbstractGenerationMethodUi *b) {
        if (a->sortOrder() != b->sortOrder())
        {
            return a->sortOrder() < b->sortOrder();
        }
        return a->methodId() < b->methodId();
    });
    return list;
}

AbstractGenerationMethodUi *AbstractGenerationMethodUi::uiForMethodId(const QString &id)
{
    return getMethodUis().value(AbstractGenerationMethod::normalizeTypeId(id), nullptr);
}

void AbstractGenerationMethodUi::onProjectSelected(GenerationPaneHost &host,
                                                   int row,
                                                   QWidget *workspaceWidget,
                                                   QWidget *toolbarWidget,
                                                   QWidget *creativeActionsWidget)
{
    Q_UNUSED(workspaceWidget);
    refreshToolbarState(host, row, host.selectedVideoRecord(),
                        toolbarWidget, creativeActionsWidget);
}

void AbstractGenerationMethodUi::refreshToolbarState(
    GenerationPaneHost &host,
    int row,
    const TableVideos::VideoRecord *selectedRecord,
    QWidget *toolbarWidget,
    QWidget *creativeActionsWidget)
{
    Q_UNUSED(host);
    Q_UNUSED(row);
    Q_UNUSED(selectedRecord);
    Q_UNUSED(toolbarWidget);
    Q_UNUSED(creativeActionsWidget);
}

AbstractGenerationMethodUi::Recorder::Recorder(AbstractGenerationMethodUi *uiMethod)
    : m_uiMethod(uiMethod)
{
    if (!uiMethod)
    {
        return;
    }
    m_id = AbstractGenerationMethod::normalizeTypeId(uiMethod->methodId());
    auto &uis = getMethodUis();
    m_previous = uis.value(m_id, nullptr);
    uis.insert(m_id, uiMethod);
}

AbstractGenerationMethodUi::Recorder::~Recorder()
{
    if (m_id.isEmpty())
    {
        return;
    }
    auto &uis = getMethodUis();
    if (uis.value(m_id, nullptr) == m_uiMethod)
    {
        if (m_previous)
        {
            uis.insert(m_id, m_previous);
        }
        else
        {
            uis.remove(m_id);
        }
    }
}
