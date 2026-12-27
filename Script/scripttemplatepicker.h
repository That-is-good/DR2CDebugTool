#ifndef SCRIPTTEMPLATEPICKER_H
#define SCRIPTTEMPLATEPICKER_H

#include <QDialog>
#include <QString>
#include <QVector>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class MemoryManager;
class GameDataReader;
class DfWordIndex;

// 一个脚本模板（expr 为绑定表达式：' word 或 cyoa{ ' word }）
struct ScriptTemplateItem {
    QString name;
    QString expr;
    QString signature;
    QString doc;
    QString source;
};

// 槽位显示名：0=cyoa 1=events 2=action 3=main_events
QString scriptTemplateSlotName(int slot);

// 槽位字段设置器：.cyoa! / .events! / .action! / .main_events!
QString scriptTemplateSlotSetter(int slot);

// 脚本模板选择框：默认列出当前词表里真正可用的模板；可切换显示全部 .df 脚本词
class ScriptTemplateDialog : public QDialog
{
    Q_OBJECT
public:
    ScriptTemplateDialog(const DfWordIndex *index, int slot, const QString &slotName,
                         const QVector<ScriptTemplateItem> &available, bool probed,
                         QWidget *parent = nullptr);

    QString selectedWord() const;
    QString selectedExpr() const;

private:
    void reload();

    const DfWordIndex *m_index = nullptr;
    int m_slot = 0;
    QString m_slotName;
    QVector<ScriptTemplateItem> m_available;
    bool m_probed = false;
    QLineEdit *m_search = nullptr;
    QCheckBox *m_showAll = nullptr;
    QTreeWidget *m_list = nullptr;
    QLabel *m_info = nullptr;
    QPushButton *m_okButton = nullptr;
};

struct ScriptTemplateProbeResult {
    QVector<ScriptTemplateItem> available;
    bool probed = false;
};

// 校验并解析选中的脚本词为可绑定表达式：
// 1. 按定义处命名空间/引用处词表栈/根词表依次验证当前游戏词表中能否找到该词；
// 2. 若词尚未加载且来源是 deathforth/*.df，会询问用户是否用 $load 临时加载
//    （会执行文件顶层代码，且脚本词为瞬态，切换区域后可能失效）。
// 返回空字符串表示用户取消或无法使用（已向用户给出提示）。
QString resolveScriptExpr(const DfWordIndex *wordIndex,
                          int slot,
                          const QString &word,
                          const QString &initialExpr,
                          MemoryManager *memMgr,
                          GameDataReader *gameData,
                          QWidget *parent);

// 用 find 探测当前词表，收集指定槽位可用的脚本模板。
// preferredThingId / preferredThingAddr：优先借用的宿主实体（避免借用拾取物/物品）；
// 未提供时优先选家具实体。探测期间临时借用宿主 ThingData.amount 接收 find 返回值，结束后还原。
ScriptTemplateProbeResult probeScriptTemplates(const DfWordIndex *wordIndex,
                                               int slot,
                                               MemoryManager *memMgr,
                                               GameDataReader *gameData,
                                               quint32 preferredThingId = 0,
                                               quint64 preferredThingAddr = 0);

#endif // SCRIPTTEMPLATEPICKER_H
