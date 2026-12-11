#ifndef WEAPONDIALOG_H
#define WEAPONDIALOG_H

#include <QDialog>
#include <QHash>
#include <QStringList>
#include <QVector>

#include "../Memory/gamedatareader.h"

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QTextBrowser;
class SpriteAtlas;

// 武器选择对话框：左侧列表筛选，右侧显示精灵预览与武器属性。
// 属性数据来自 GameDataReader::readAllWeaponInfo()，只读展示。
class WeaponDialog : public QDialog
{
    Q_OBJECT
public:
    WeaponDialog(const QStringList &weaponNames,
                 const QVector<WeaponInfo> &weaponInfos,
                 SpriteAtlas *atlas,
                 QWidget *parent = nullptr);

    int selectedWeaponIndex() const { return m_selectedIndex; }

private slots:
    void onItemDoubleClicked(QListWidgetItem *item);
    void onFilterChanged(const QString &text);
    void onCurrentItemChanged(QListWidgetItem *current, QListWidgetItem *previous);

private:
    QLineEdit *m_filterEdit = nullptr;
    QListWidget *m_listWidget = nullptr;
    QLabel *m_preview = nullptr;
    QTextBrowser *m_details = nullptr;

    QStringList m_allNames;
    QVector<WeaponInfo> m_infos;
    QHash<int, int> m_infoPos;   // 武器索引 -> m_infos 下标
    SpriteAtlas *m_atlas = nullptr;
    int m_selectedIndex = -1;

    void refillList(const QString &filter);
    void showWeapon(int index);
};

#endif // WEAPONDIALOG_H
