#include "weapondialog.h"

#include "../Spawn/spriteatlas.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QSpinBox>
#include <algorithm>
#include <cmath>

namespace {

QString num(double value, int decimals)
{
    return QString::number(value, 'f', decimals);
}

// 0~1 的系数同时显示原值与百分比，便于阅读
QString ratio(double value)
{
    return QStringLiteral("%1 (%2%)").arg(num(value, 3)).arg(num(value * 100.0, 1));
}

// 原生伤害函数 sub_45DAE0：每次命中 = floor(min(power × 随机 1~5, power_max))。
// 普通弹丸的 power_max 由 sub_460260 固定写入 5.0，因此单次命中最多 5 点。
// 这里按 5 种掷值分别取整后求期望，例如 power 2.5 → (2+5+5+5+5)/5 = 4.4。
constexpr double kProjectilePowerMax = 5.0;

double expectedHitDamage(double power)
{
    double sum = 0.0;
    for (int roll = 1; roll <= 5; ++roll)
        sum += std::floor(std::min(power * roll, kProjectilePowerMax));
    return sum / 5.0;
}

} // namespace

WeaponDialog::WeaponDialog(const QStringList &weaponNames,
                           const QVector<WeaponInfo> &weaponInfos,
                           SpriteAtlas *atlas,
                           QWidget *parent)
    : QDialog(parent)
    , m_allNames(weaponNames)
    , m_infos(weaponInfos)
    , m_atlas(atlas)
{
    if (m_allNames.isEmpty()) {
        for (const WeaponInfo &weapon : m_infos)
            m_allNames.append(weapon.name);
    }
    for (int i = 0; i < m_infos.size(); ++i)
        m_infoPos.insert(m_infos.at(i).index, i);

    setWindowTitle(tr("选择武器"));
    resize(820, 560);

    auto *mainLayout = new QHBoxLayout(this);

    // 左：筛选 + 武器列表
    auto *leftLayout = new QVBoxLayout();
    leftLayout->addWidget(new QLabel(tr("筛选:"), this));
    m_filterEdit = new QLineEdit(this);
    m_filterEdit->setPlaceholderText(tr("输入名称或ID筛选..."));
    leftLayout->addWidget(m_filterEdit);
    m_listWidget = new QListWidget(this);
    leftLayout->addWidget(m_listWidget, 1);
    mainLayout->addLayout(leftLayout, 1);

    // 右：精灵预览 + 属性
    auto *rightLayout = new QVBoxLayout();
    m_preview = new QLabel(this);
    m_preview->setFixedSize(128, 128);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFrameShape(QFrame::StyledPanel);
    m_preview->setText(tr("无预览"));
    rightLayout->addWidget(m_preview, 0, Qt::AlignHCenter);

    auto *hitRow = new QHBoxLayout();
    hitRow->addWidget(new QLabel(tr("每次击发命中次数:"), this));
    m_hitsPerShotSpin = new QSpinBox(this);
    m_hitsPerShotSpin->setRange(1, 3);
    m_hitsPerShotSpin->setValue(m_hitsPerShot);
    m_hitsPerShotSpin->setToolTip(tr("同一目标在一次击发中被命中的次数。脚本层穿透会新建一颗弹丸，"
                                     "新弹丸的 lasthit_id 是全新的，所以能再次命中同一个僵尸；"
                                     "原弹丸的 lasthit_id 未清零，不会对同一目标重复扣血。"
                                     "穿透继续命中其他目标属于额外收益，单体 DPS 不统计。"));
    hitRow->addWidget(m_hitsPerShotSpin);
    hitRow->addStretch();
    rightLayout->addLayout(hitRow);

    m_details = new QTextBrowser(this);
    m_details->setOpenExternalLinks(false);
    rightLayout->addWidget(m_details, 1);
    mainLayout->addLayout(rightLayout, 1);

    connect(m_filterEdit, &QLineEdit::textChanged, this, &WeaponDialog::onFilterChanged);
    connect(m_listWidget, &QListWidget::itemDoubleClicked, this, &WeaponDialog::onItemDoubleClicked);
    connect(m_listWidget, &QListWidget::currentItemChanged, this,
            &WeaponDialog::onCurrentItemChanged);
    connect(m_hitsPerShotSpin, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &WeaponDialog::onHitsPerShotChanged);

    refillList(QString());
}

void WeaponDialog::refillList(const QString &filter)
{
    m_listWidget->clear();
    for (int i = 0; i < m_allNames.size(); ++i) {
        // 空洞索引（脚本/代码未注册的武器槽）不显示
        if (m_allNames.at(i).isEmpty())
            continue;
        if (!filter.isEmpty()) {
            // 同时匹配索引和名称
            const bool matchIdx = QString::number(i).contains(filter);
            const bool matchName = m_allNames.at(i).contains(filter, Qt::CaseInsensitive);
            if (!matchIdx && !matchName)
                continue;
        }
        auto *item = new QListWidgetItem(QStringLiteral("[%1] %2").arg(i).arg(m_allNames.at(i)),
                                         m_listWidget);
        item->setData(Qt::UserRole, i);
    }
    // 默认选中第一项，让右侧立即有内容
    if (m_listWidget->count() > 0)
        m_listWidget->setCurrentRow(0);
    else
        showWeapon(-1);
}

void WeaponDialog::onFilterChanged(const QString &text)
{
    refillList(text);
}

void WeaponDialog::onCurrentItemChanged(QListWidgetItem *current, QListWidgetItem *previous)
{
    Q_UNUSED(previous)
    showWeapon(current ? current->data(Qt::UserRole).toInt() : -1);
}

void WeaponDialog::onItemDoubleClicked(QListWidgetItem *item)
{
    if (item) {
        m_selectedIndex = item->data(Qt::UserRole).toInt();
        accept();
    }
}

void WeaponDialog::onHitsPerShotChanged(int value)
{
    m_hitsPerShot = value;
    if (m_currentIndex >= 0)
        showWeapon(m_currentIndex);
}

void WeaponDialog::showWeapon(int index)
{
    m_selectedIndex = index;
    m_currentIndex = index;
    const int pos = m_infoPos.value(index, -1);
    if (pos < 0 || pos >= m_infos.size()) {
        m_preview->setPixmap(QPixmap());
        m_preview->setText(tr("无预览"));
        m_details->setHtml(QStringLiteral("<p>%1</p>")
                               .arg(tr("没有可用的武器属性数据。").toHtmlEscaped()));
        return;
    }

    const WeaponInfo &weapon = m_infos.at(pos);

    // 精灵预览
    QPixmap pixmap;
    if (m_atlas && m_atlas->isReady() && weapon.spriteId != 0)
        pixmap = m_atlas->pixmap(weapon.spriteId, 120);
    if (!pixmap.isNull()) {
        m_preview->setPixmap(pixmap);
    } else {
        m_preview->setPixmap(QPixmap());
        m_preview->setText(tr("无预览"));
    }

    QStringList rows;
    auto addSection = [&rows](const QString &title) {
        rows << QStringLiteral("<tr><td colspan=\"2\" style=\"padding-top:8px;"
                               "color:#4a90e2;font-weight:bold;\">%1</td></tr>")
                    .arg(title.toHtmlEscaped());
    };
    auto addRow = [&rows](const QString &key, const QString &value) {
        rows << QStringLiteral("<tr><td style=\"color:#888;padding-right:12px;"
                               "white-space:nowrap;\">%1</td><td>%2</td></tr>")
                    .arg(key.toHtmlEscaped(), value.toHtmlEscaped());
    };

    addSection(tr("基础"));
    addRow(tr("索引"), QString::number(weapon.index));
    addRow(tr("名称"), weapon.name);
    addRow(tr("精灵 ID"), QString::number(weapon.spriteId));

    // 近战最终攻击间隔：原生 sub_45BB50 对近战有 36~300 帧（60Hz）限制，
    // 并乘角色属性系数。这里按“属性无加成（系数=1）”计算，即 0.6~5.0 秒。
    constexpr double kBaseAttackInterval = 0.6;   // 36 ticks
    constexpr double kMaxAttackInterval = 5.0;    // 300 ticks
    const double meleeInterval = qBound(kBaseAttackInterval,
                                        static_cast<double>(weapon.cooldown),
                                        kMaxAttackInterval);
    const double expectedHits = 1.0 + static_cast<double>(weapon.meleeExtraHits)
                                        * static_cast<double>(weapon.meleeExtraChance);
    const double meleeDamage = expectedHitDamage(weapon.power);
    const double meleeDps = meleeDamage / meleeInterval;
    const double groupDps = meleeDps * expectedHits;

    addSection(tr("近战"));
    addRow(tr("近战伤害"), num(weapon.power, 3));
    addRow(tr("攻击冷却"), tr("%1 秒").arg(num(weapon.cooldown, 3)));
    addRow(tr("攻击间隔"), tr("%1 秒（下限 0.6，属性按 1 计）").arg(num(meleeInterval, 3)));
    addRow(tr("击退力"), num(weapon.knockback, 3));
    addRow(tr("群体攻击"), QString::number(weapon.meleeExtraHits));
    addRow(tr("群体攻击概率"), ratio(weapon.meleeExtraChance));
    addRow(tr("群体DPS期望（理论）"), tr("%1（命中期望 %2）")
                                         .arg(num(groupDps, 2), num(expectedHits, 2)));
    addRow(tr("攻击范围"), num(weapon.meleeRange, 3));
    addRow(tr("单次命中伤害期望"), num(meleeDamage, 2));
    addRow(tr("单体近战DPS（理论上限）"), num(meleeDps, 2));

    // 枪械：
    // 每次击发消耗 shell_count 发弹药（0 按 1），每发弹丸数为 projectiles（0 按 1）。
    // 弹容量：有转轮发数时按 revolver，否则按 ammo_max。
    // 实测表明枪械的射击循环取 reload（0x174），cooldown（0x084）只用于近战。
    const int shellsPerAttack = qMax<int>(weapon.shellCount, 1);
    const int pelletsPerShell = qMax<int>(weapon.projectiles, 1);
    const int capacity = weapon.revolver > 0 ? weapon.revolver : weapon.ammoMax;
    const int hitsPerShot = m_hitsPerShot;
    // 穿透分两层：
    //   引擎层——弹丸击杀目标后按 shoot_thru 判定是否继续飞行，威力不衰减，可连续穿多只；
    //   脚本层——弹丸 FREE 且预算未用尽时新建弹丸，power/击退/shoot_thru ×0.82、
    //           power_max 回落 5.0，所以打同一目标的第 2、3 次命中威力依次衰减。
    double chainDamage = 0.0;
    double chainPower = weapon.shotPower;
    QStringList chainParts;
    for (int k = 0; k < hitsPerShot; ++k) {
        const double dmg = expectedHitDamage(chainPower);
        chainDamage += dmg;
        chainParts << num(dmg, 2);
        chainPower *= 0.82;
    }
    const double damagePerHit = expectedHitDamage(weapon.shotPower);
    const double damagePerAttack = chainDamage * pelletsPerShell * shellsPerAttack;
    const double reloadPerAttack = capacity > 0
        ? static_cast<double>(weapon.reload) * shellsPerAttack / capacity
        : static_cast<double>(weapon.reload) * shellsPerAttack;
    const double fireInterval = weapon.reload > 0.0f
        ? static_cast<double>(weapon.reload)
        : qMax(static_cast<double>(weapon.cooldown), kBaseAttackInterval);
    const double attackInterval = fireInterval + reloadPerAttack;
    const double rangedDps = attackInterval > 0.0001 ? damagePerAttack / attackInterval : 0.0;

    addSection(tr("枪械"));
    if (weapon.wielderHandler != 0)
        addRow(tr("脚本开火"), tr("是（伤害可能被脚本覆盖，DPS 仅供参考）"));
    addRow(tr("射击威力"), num(weapon.shotPower, 3));
    addRow(tr("单次命中伤害期望"), tr("%1（power_max 5.0 截断）").arg(num(damagePerHit, 2)));
    addRow(tr("伤害上限 power_max"), tr("5.0（弹丸创建时固定写入，脚本穿透新建弹丸时回落为 5.0；"
                                         "脚本开火的武器可能另行改写）"));
    addRow(tr("弹丸半径（+0x114）"), num(weapon.bulletRad, 3));
    addRow(tr("爆炸系数 boom_factor"), num(weapon.boomFactor, 3));
    addRow(tr("射击击退"), num(weapon.shotKnockback, 3));
    addRow(tr("普通穿透"), ratio(weapon.shootThru));
    addRow(tr("线性穿透缩放"), tr("%1（属性按 1 计）").arg(num(weapon.shootThruScale, 3)));
    addRow(tr("换弹时间（兼射击循环）"), tr("%1 秒").arg(num(weapon.reload, 3)));
    addRow(tr("弹匣容量（ammo_max）"), QString::number(weapon.ammoMax));
    addRow(tr("转轮发数（revolver）"), QString::number(weapon.revolver));
    addRow(tr("弹丸数（projectiles）"), QString::number(weapon.projectiles));
    addRow(tr("每次击发弹药数（shell_count）"), QString::number(weapon.shellCount));
    addRow(tr("有效弹容量"), QStringLiteral("%1（%2）")
                                  .arg(capacity)
                                  .arg(weapon.revolver > 0 ? tr("转轮发数") : tr("弹匣容量")));
    addRow(tr("射击间隔"), tr("%1 秒（取 reload）").arg(num(fireInterval, 3)));
    addRow(tr("每次攻击换弹均摊"), tr("%1 秒").arg(num(reloadPerAttack, 3)));
    addRow(tr("每次击发命中次数"), QString::number(hitsPerShot));
    addRow(tr("穿透链单目标伤害"), hitsPerShot > 1
                                       ? tr("%1（%2，脚本层 ×0.82 衰减）")
                                             .arg(num(chainDamage, 2), chainParts.join(QStringLiteral(" + ")))
                                       : num(chainDamage, 2));
    addRow(tr("每次攻击理论伤害"), tr("%1（%2 弹丸 × %3 次命中）")
                                       .arg(num(damagePerAttack, 2))
                                       .arg(pelletsPerShell * shellsPerAttack)
                                       .arg(hitsPerShot));
    addRow(tr("单体远程DPS（理论上限）"), tr("%1（单目标、全弹丸命中，不含穿透额外目标）")
                                             .arg(num(rangedDps, 2)));

    addSection(tr("瞄准 / 命中"));
    addRow(tr("瞄准辅助 targeting"), weapon.targeting ? tr("是（对僵尸启用）") : tr("否"));
    addRow(tr("枪械技能 gun_skill"), weapon.gunSkill ? tr("是") : tr("否"));
    addRow(tr("准星漂移 lock_drift"), num(weapon.lockDrift, 3));
    addRow(tr("预判距离 range_guess"), num(weapon.rangeGuess, 2));
    addRow(tr("瞄准锥角 range_cone"), num(weapon.rangeCone, 2));
    addRow(tr("锥角半角（×0.5）"), num(weapon.rangeCone * 0.5, 2));
    addRow(tr("瞄准缩放 range_aim_scale"), num(weapon.rangeAimScale, 2));
    addRow(tr("技能角度范围 skill_angle_range"), num(weapon.skillAngleRange, 2));

    addSection(tr("说明"));
    addRow(tr("伤害口径"), tr("每次命中 = floor(min(power × 随机 1~5, power_max))；普通弹丸 power_max 固定 5.0，"
                              "近战/枪械共用，Strength 不影响伤害"));
    addRow(tr("命中判定"), tr("没有随机命中率：弹丸几何上碰到目标才算命中；targeting=1 时对僵尸有瞄准辅助，"
                              "判定 |目标角度 − 瞄准角度| ≤ range_cone × 0.5，家具不触发"));
    addRow(tr("实测对比"), tr("伤害数字会被目标剩余血量截断；单发威力超过 5 后实际每击最多 5 点"));
    addRow(tr("近战间隔"), tr("冷却与角色属性共同决定，原生下限 0.6 秒（属性按 1 计）；疲劳会拉低实际输出"));
    addRow(tr("枪械射速"), tr("由 reload 决定，cooldown 只用于近战"));
    addRow(tr("击杀穿透（引擎层）"), tr("弹丸每帧取最近的存活目标结算：目标 hp > 0 时弹丸销毁，hp ≤ 0 时按 "
                                        "(1 + random(0..8)/常数 × 射手 def) × shoot_thru > random(0..1) 判定是否继续飞行；"
                                        "继续飞行时威力不衰减，shoot_thru = 1.0 实测可连穿 3 只 1 血僵尸"));
    addRow(tr("脚本穿透（continue_pen）"), tr("弹丸 FREE 且预算未用尽时，在旧弹丸位置新建一颗：power/击退/shoot_thru × 0.82、"
                                             "power_max 回落 5.0、lasthit_id 全新，所以同一目标会被再打一次；"
                                             "这就是“每次击发命中次数”。原版武器脚本（weapondef.df 的 continue_pen）与本 mod 枪械都用这套"));
    addRow(tr("脚本改写 power_max"), tr("本 mod 步枪开火时会把首发的 power_max 覆盖为 10（实测单次命中打出 7 点），"
                                       "穿透新建的弹丸仍回到 5.0；对话框按引擎默认 5.0 折算，这类武器实测会高于显示值"));
    addRow(tr("弹丸半径"), tr("+0x114 写入弹丸 hitcheck.rad（+0x11C），决定碰撞半径，"
                              "配合 shoot_thru 决定能否继续穿透到下一个目标；它不是 DF 注册字段"));
    addRow(tr("远程DPS"), tr("理论上限：全弹丸命中、无距离衰减；射击间隔取 reload，换弹按弹容量均摊；"
                             "未计入 Perk（RETINA ×1.5、TRACHEA ×0.75、PANCREAS ×0.5 等脚本修正）"));

    const QString html = QStringLiteral(
        "<html><body style=\"font-family:Consolas,'Microsoft YaHei';font-size:12px;\">"
        "<table cellspacing=\"0\" cellpadding=\"2\">%1</table></body></html>")
        .arg(rows.join(QString()));
    m_details->setHtml(html);
}
