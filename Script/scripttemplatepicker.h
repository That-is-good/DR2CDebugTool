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
class DfWordIndex;

// 一个脚本模板（最终直接通过游戏词典查出 xt 并写入实体/角色字段）
struct ScriptTemplateItem {
    QString name;
    QString signature;
    QString doc;
    QString source;
    bool loaded = false; // 当前游戏词典中是否已有该词（probed=true 时有效）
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

// 直接查询当前游戏 DeathForth 词典，把选中的脚本词解析为脚本字 xt。
// 依次按定义命名空间、该槽位引用处词表栈、其他槽位引用词表栈、cyoa、根词表查找；
// 不执行任何脚本、不自动 $load 文件；返回 0 表示当前词典里没有可用词条。
quint32 resolveScriptWordXt(const DfWordIndex *wordIndex,
                            int slot,
                            const QString &word,
                            MemoryManager *memMgr);

// 直接查询当前游戏词典，收集指定槽位的脚本模板并标注 loaded；
// cyoa 槽位同时收录 cyoa:/cyoa-blank:/cyoa-interactee: 定义的入口脚本（含 deck/card-pair 引用的雇佣脚本）。
// 不执行脚本、不临时生成实体；词典查询不可用（未附加/布局未识别）时 probed=false。
ScriptTemplateProbeResult probeScriptTemplates(const DfWordIndex *wordIndex,
                                               int slot,
                                               MemoryManager *memMgr);

// 先原生查词；若当前词典没有该词，经用户确认后读取该词来源 .df 交给游戏脚本编译器加载，
// 再原生查词得到 xt。用于测试未加载的脚本（如 OPPmode.df / testregion.df 中的雇佣 cyoa）。
quint32 resolveScriptWordXtWithLoad(const DfWordIndex *wordIndex,
                                    int slot,
                                    const QString &word,
                                    MemoryManager *memMgr,
                                    QWidget *parent);

#endif // SCRIPTTEMPLATEPICKER_H
