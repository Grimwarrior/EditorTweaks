#include "HotkeyEditorDialog.h"
#include "HotkeyManager.h"
#include "HotkeyScopes.h"
#include "QtStringUtil.h"

#include <AzCore/Casting/numeric_cast.h>

#include <QBrush>
#include <QColor>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QList>
#include <QModelIndex>
#include <QPushButton>
#include <QSet>
#include <QStringList>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace EditorTweaks
{
    namespace
    {
        //! Sentinel offered at the end of the picker for actions not in the catalogue.
        const QString CustomIdentifierChoice = QStringLiteral("Other — type an identifier…");

        //! Scope label for Action Manager bindings, which belong to no particular window.
        const QString EditorActionsScope = QStringLiteral("Editor Actions");

    } // namespace

    void SingleChordKeySequenceEdit::keyPressEvent(QKeyEvent* event)
    {
        QKeySequenceEdit::keyPressEvent(event);

        const QKeySequence sequence = keySequence();
        if (sequence.count() > 1)
        {
            // Keep the chord just typed and drop everything before it.
            setKeySequence(QKeySequence(sequence[sequence.count() - 1]));
        }
    }

    HotkeyEditorDialog::HotkeyEditorDialog(QWidget* parent)
        : QDialog(parent)
    {
        setWindowTitle(QStringLiteral("Hotkey Editor"));
        setMinimumSize(640, 420);

        auto* layout = new QVBoxLayout(this);

        auto* info = new QLabel(
            QStringLiteral("Assign a key to any editor action. Editor Actions are bound properly by "
                           "identifier; other rows target a command inside a tool window and are "
                           "matched by name, so they apply when that window next opens."),
            this);
        info->setWordWrap(true);
        layout->addWidget(info);

        m_table = new QTableWidget(0, ColumnCount, this);
        m_table->setHorizontalHeaderLabels({ QStringLiteral("Key"), QStringLiteral("Scope"),
                                             QStringLiteral("Action"), QStringLiteral("Action Identifier") });
        m_table->horizontalHeader()->setSectionResizeMode(ColumnKey, QHeaderView::ResizeToContents);
        m_table->horizontalHeader()->setSectionResizeMode(ColumnScope, QHeaderView::ResizeToContents);
        m_table->horizontalHeader()->setSectionResizeMode(ColumnAction, QHeaderView::ResizeToContents);
        m_table->horizontalHeader()->setSectionResizeMode(ColumnIdentifier, QHeaderView::Stretch);
        m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        layout->addWidget(m_table);

        PopulateFromSettings();

        auto* buttonRow = new QHBoxLayout();

        auto* addButton = new QPushButton(QStringLiteral("Add"), this);
        connect(addButton, &QPushButton::clicked, this, &HotkeyEditorDialog::OnAddClicked);
        buttonRow->addWidget(addButton);

        auto* addFromWindowButton = new QPushButton(QStringLiteral("Add from Window"), this);
        addFromWindowButton->setToolTip(QStringLiteral(
            "Bind a command inside a tool window — Script Canvas, the UI Editor, Landscape Canvas. "
            "The window has to be open for its commands to be listed."));
        connect(addFromWindowButton, &QPushButton::clicked, this, &HotkeyEditorDialog::OnAddFromWindowClicked);
        buttonRow->addWidget(addFromWindowButton);

        auto* removeButton = new QPushButton(QStringLiteral("Remove Selected"), this);
        connect(removeButton, &QPushButton::clicked, this, &HotkeyEditorDialog::OnRemoveClicked);
        buttonRow->addWidget(removeButton);

        buttonRow->addStretch();

        auto* saveButton = new QPushButton(QStringLiteral("Save"), this);
        saveButton->setDefault(true);
        connect(saveButton, &QPushButton::clicked, this, &HotkeyEditorDialog::OnSaveClicked);
        buttonRow->addWidget(saveButton);

        auto* cancelButton = new QPushButton(QStringLiteral("Cancel"), this);
        connect(cancelButton, &QPushButton::clicked, this, &HotkeyEditorDialog::reject);
        buttonRow->addWidget(cancelButton);

        layout->addLayout(buttonRow);
    }

    void HotkeyEditorDialog::PopulateFromSettings()
    {
        m_table->setRowCount(0);

        for (const HotkeyManager::Binding& binding : HotkeyManager::LoadBindings())
        {
            AddRow(
                ToQString(binding.m_keySequence),
                binding.m_scope.empty() ? EditorActionsScope : ToQString(binding.m_scope),
                ToQString(binding.m_actionIdentifier));
        }

        ValidateRows();
    }

    void HotkeyEditorDialog::AddRow(
        const QString& keySequence, const QString& scope, const QString& actionIdentifier)
    {
        const int row = m_table->rowCount();
        m_table->insertRow(row);

        // The capture field lives in a container so it gets a little padding inside the cell -
        // setCellWidget otherwise butts it right up against the grid lines.
        auto* keyContainer = new QWidget(m_table);
        auto* keyLayout = new QHBoxLayout(keyContainer);
        keyLayout->setContentsMargins(2, 2, 2, 2);

        auto* keyEdit = new SingleChordKeySequenceEdit(keyContainer);
        keyEdit->setKeySequence(QKeySequence(keySequence));
        keyLayout->addWidget(keyEdit);

        connect(
            keyEdit, &QKeySequenceEdit::keySequenceChanged, this, [this](const QKeySequence&) { ValidateRows(); });

        m_table->setCellWidget(row, ColumnKey, keyContainer);

        m_table->setItem(row, ColumnScope, new QTableWidgetItem(scope));
        m_table->setItem(row, ColumnAction, new QTableWidgetItem(QString()));
        m_table->setItem(row, ColumnIdentifier, new QTableWidgetItem(actionIdentifier));
        m_table->setRowHeight(row, 36);
    }

    void HotkeyEditorDialog::OnAddClicked()
    {
        const AZStd::vector<HotkeyManager::CatalogueEntry> catalogue = HotkeyManager::Catalogue();

        QStringList choices;
        choices.reserve(aznumeric_cast<int>(catalogue.size()) + 1);
        for (const HotkeyManager::CatalogueEntry& entry : catalogue)
        {
            choices.append(QString::fromUtf8(entry.m_name));
        }
        choices.append(CustomIdentifierChoice);

        bool accepted = false;
        const QString choice = QInputDialog::getItem(
            this, QStringLiteral("Add Hotkey"), QStringLiteral("Action:"), choices, 0, false, &accepted);

        if (!accepted)
        {
            return;
        }

        QString identifier;
        if (choice == CustomIdentifierChoice)
        {
            identifier = QInputDialog::getText(
                this, QStringLiteral("Add Hotkey"),
                QStringLiteral("Action identifier (for example o3de.action.view.goToPosition):"),
                QLineEdit::Normal, QString(), &accepted);

            if (!accepted || identifier.isEmpty())
            {
                return;
            }
        }
        else
        {
            const int index = choices.indexOf(choice);
            if (index < 0 || index >= aznumeric_cast<int>(catalogue.size()))
            {
                return;
            }
            identifier = QString::fromUtf8(catalogue[aznumeric_cast<size_t>(index)].m_identifier);
        }

        AddRow(QString(), EditorActionsScope, identifier);
        ValidateRows();
    }

    void HotkeyEditorDialog::OnAddFromWindowClicked()
    {
        const AZStd::vector<AZStd::string> scopes = HotkeyScopes::OpenScopes();
        if (scopes.empty())
        {
            QMessageBox::information(
                this, QStringLiteral("Add from Window"),
                QStringLiteral("No tool windows are open.\n\nA window's commands only exist once it has "
                               "been opened, so open the tool you want to rebind and try again."));
            return;
        }

        QStringList scopeChoices;
        scopeChoices.reserve(aznumeric_cast<int>(scopes.size()));
        for (const AZStd::string& scope : scopes)
        {
            scopeChoices.append(ToQString(scope));
        }

        bool accepted = false;
        const QString scopeChoice = QInputDialog::getItem(
            this, QStringLiteral("Add from Window"), QStringLiteral("Window:"), scopeChoices, 0, false, &accepted);

        if (!accepted || scopeChoice.isEmpty())
        {
            return;
        }

        const AZStd::vector<HotkeyScopes::ScopedAction> actions =
            HotkeyScopes::ActionsInScope(ToAZString(scopeChoice));

        if (actions.empty())
        {
            return;
        }

        // Labelled with the key it already has, so the user can see what they are about to replace.
        QStringList actionChoices;
        actionChoices.reserve(aznumeric_cast<int>(actions.size()));
        for (const HotkeyScopes::ScopedAction& action : actions)
        {
            QString label = ToQString(action.m_displayName);
            if (!action.m_currentKeySequence.empty())
            {
                label += QStringLiteral("  (%1)").arg(ToQString(action.m_currentKeySequence));
            }
            actionChoices.append(label);
        }

        const QString actionChoice = QInputDialog::getItem(
            this, QStringLiteral("Add from Window"), QStringLiteral("Command:"), actionChoices, 0, false, &accepted);

        if (!accepted)
        {
            return;
        }

        const int index = actionChoices.indexOf(actionChoice);
        if (index < 0 || index >= aznumeric_cast<int>(actions.size()))
        {
            return;
        }

        const HotkeyScopes::ScopedAction& chosen = actions[aznumeric_cast<size_t>(index)];
        AddRow(ToQString(chosen.m_currentKeySequence), scopeChoice, ToQString(chosen.m_actionKey));
        ValidateRows();
    }

    void HotkeyEditorDialog::OnRemoveClicked()
    {
        QSet<int> rows;
        for (const QModelIndex& index : m_table->selectionModel()->selectedIndexes())
        {
            rows.insert(index.row());
        }

        QList<int> sorted = rows.values();
        std::sort(sorted.begin(), sorted.end(), std::greater<int>());

        for (const int row : sorted)
        {
            m_table->removeRow(row);
        }

        ValidateRows();
    }

    void HotkeyEditorDialog::ValidateRows()
    {
        // Count each key so duplicates can be flagged. Two actions on one key is not an error the
        // Action Manager rejects - Qt just reports the shortcut as ambiguous at runtime and fires
        // neither - so it is worth surfacing here where it can still be fixed.
        // Scoped rows are excluded: their keys only apply inside one window, so two of them
        // sharing a chord is not a clash.
        QHash<QString, int> keyCounts;
        for (int row = 0; row < m_table->rowCount(); ++row)
        {
            QTableWidgetItem* scopeItem = m_table->item(row, ColumnScope);
            if (scopeItem == nullptr || scopeItem->text() != EditorActionsScope)
            {
                continue;
            }

            auto* keyEdit = m_table->cellWidget(row, ColumnKey)->findChild<SingleChordKeySequenceEdit*>();
            if (keyEdit != nullptr && !keyEdit->keySequence().isEmpty())
            {
                ++keyCounts[keyEdit->keySequence().toString()];
            }
        }

        for (int row = 0; row < m_table->rowCount(); ++row)
        {
            QTableWidgetItem* identifierItem = m_table->item(row, ColumnIdentifier);
            QTableWidgetItem* nameItem = m_table->item(row, ColumnAction);
            QTableWidgetItem* scopeItem = m_table->item(row, ColumnScope);
            if (identifierItem == nullptr || nameItem == nullptr || scopeItem == nullptr)
            {
                continue;
            }

            const AZStd::string identifier = ToAZString(identifierItem->text());
            const bool scoped = scopeItem->text() != EditorActionsScope;

            auto* keyEdit = m_table->cellWidget(row, ColumnKey)->findChild<SingleChordKeySequenceEdit*>();
            const QString keyText = keyEdit != nullptr ? keyEdit->keySequence().toString() : QString();
            const bool duplicate = !keyText.isEmpty() && keyCounts.value(keyText) > 1;

            if (scoped)
            {
                // A window's action cannot be checked against the Action Manager, which has never
                // heard of it. Nor is a duplicate key meaningful across scopes - two windows may
                // each use Ctrl+D for their own thing without any conflict. So the row is simply
                // shown as what it is.
                nameItem->setText(identifierItem->text());
                nameItem->setForeground(QBrush());
                nameItem->setToolTip(QStringLiteral(
                    "A command inside \"%1\". Matched by name when that window opens.").arg(scopeItem->text()));
                continue;
            }

            const bool registered = HotkeyManager::IsActionRegistered(identifier);

            if (!registered)
            {
                nameItem->setText(QStringLiteral("Unknown action"));
                nameItem->setForeground(QBrush(QColor(0xCC, 0x55, 0x55)));
                nameItem->setToolTip(QStringLiteral(
                    "No action is registered with this identifier. It may belong to a gem that is "
                    "not enabled, or it may be a typo."));
                continue;
            }

            const AZStd::string name = HotkeyManager::GetActionName(identifier);
            nameItem->setText(QString::fromUtf8(name.c_str()));

            if (duplicate)
            {
                nameItem->setForeground(QBrush(QColor(0xD8, 0x9A, 0x3A)));
                nameItem->setToolTip(QStringLiteral(
                    "Another action is bound to the same key. Qt treats that as ambiguous and will "
                    "trigger neither."));
            }
            else
            {
                nameItem->setForeground(QBrush());
                nameItem->setToolTip(QString());
            }
        }
    }

    void HotkeyEditorDialog::OnSaveClicked()
    {
        AZStd::vector<HotkeyManager::Binding> bindings;
        bindings.reserve(aznumeric_cast<size_t>(m_table->rowCount()));

        for (int row = 0; row < m_table->rowCount(); ++row)
        {
            QTableWidgetItem* identifierItem = m_table->item(row, ColumnIdentifier);
            if (identifierItem == nullptr || identifierItem->text().isEmpty())
            {
                continue;
            }

            auto* keyEdit = m_table->cellWidget(row, ColumnKey)->findChild<SingleChordKeySequenceEdit*>();

            QTableWidgetItem* scopeItem = m_table->item(row, ColumnScope);
            const QString scopeText = scopeItem != nullptr ? scopeItem->text() : EditorActionsScope;

            HotkeyManager::Binding binding;
            // "Editor Actions" is a label, not a scope - it is stored as empty, which is what
            // marks a binding as belonging to the Action Manager.
            binding.m_scope = scopeText == EditorActionsScope ? AZStd::string() : ToAZString(scopeText);
            binding.m_actionIdentifier = ToAZString(identifierItem->text());
            // An empty key is kept deliberately rather than dropped: it is how a user says "this
            // action should have no shortcut", which has to override the default the owning gem
            // assigned.
            binding.m_keySequence = keyEdit != nullptr ? ToAZString(keyEdit->keySequence().toString()) : AZStd::string();

            bindings.push_back(AZStd::move(binding));
        }

        HotkeyManager::SaveBindings(bindings);
        HotkeyManager::ApplyBindings();

        // Scoped bindings normally land when a window is next focused, but a window the user just
        // picked from is open right now and has already been marked as handled - so push to it
        // directly, otherwise the change would not show until the tool is closed and reopened.
        HotkeyScopes::ApplyBindingsToOpenWindows();

        accept();
    }
} // namespace EditorTweaks
