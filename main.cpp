#include "highlighter.h"
#include "syntax_settings.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFontDatabase>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QListView>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStatusBar>
#include <QStringListModel>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextCursor>
#include <QTextStream>
#include <QToolBar>
#include <QTreeView>
#include <QVBoxLayout>
#include <memory>

// ============================================================
// CodeEditor: QPlainTextEdit with file path & title metadata
// ============================================================
class CodeEditor : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit CodeEditor(const QString& title, const QString& filePath = QString(),
                        QWidget* parent = nullptr)
        : QPlainTextEdit(parent), baseTitle_(title), filePath_(filePath) {
        setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    }

    QString filePath() const { return filePath_; }
    void setFilePath(const QString& path) {
        filePath_ = path;
        baseTitle_ = QFileInfo(path).fileName();
    }

    QString baseTitle() const { return baseTitle_; }
    bool isUntitled() const { return filePath_.isEmpty(); }

    QString displayTitle() const {
        return document()->isModified() ? (baseTitle_ + "*") : baseTitle_;
    }

private:
    QString baseTitle_;
    QString filePath_;
};

// ============================================================
// Custom Exit Dialog (QDialog + QTableWidget)
// ============================================================
class UnsavedChangesDialog : public QDialog {
    Q_OBJECT

public:
    enum ResultAction { SaveAll, DiscardAll, Cancel };

    explicit UnsavedChangesDialog(const QVector<CodeEditor*>& modifiedEditors,
                                  QWidget* parent = nullptr)
        : QDialog(parent), resultAction_(Cancel) {
        setWindowTitle("Несохраненные документы");
        resize(560, 300);

        auto* layout = new QVBoxLayout(this);
        layout->addWidget(new QLabel("Следующие документы были изменены. Сохранить перед выходом?", this));

        auto* table = new QTableWidget(modifiedEditors.size(), 2, this);
        table->setHorizontalHeaderLabels({"Имя файла", "Расположение"});
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->horizontalHeader()->setStretchLastSection(true);
        table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);

        for (int i = 0; i < modifiedEditors.size(); ++i) {
            CodeEditor* ed = modifiedEditors[i];
            table->setItem(i, 0, new QTableWidgetItem(ed->baseTitle()));
            QString location = ed->isUntitled()
                                   ? "Новый документ (не сохранен)"
                                   : QFileInfo(ed->filePath()).absolutePath();
            table->setItem(i, 1, new QTableWidgetItem(location));
        }
        layout->addWidget(table);

        auto* buttons = new QDialogButtonBox(this);
        QPushButton* saveBtn = buttons->addButton("Сохранить все", QDialogButtonBox::AcceptRole);
        QPushButton* discardBtn = buttons->addButton("Не сохранять", QDialogButtonBox::DestructiveRole);
        QPushButton* cancelBtn = buttons->addButton("Отмена", QDialogButtonBox::RejectRole);

        connect(saveBtn, &QPushButton::clicked, this, [this]() {
            resultAction_ = SaveAll;
            accept();
        });
        connect(discardBtn, &QPushButton::clicked, this, [this]() {
            resultAction_ = DiscardAll;
            accept();
        });
        connect(cancelBtn, &QPushButton::clicked, this, [this]() {
            resultAction_ = Cancel;
            reject();
        });

        layout->addWidget(buttons);
    }

    ResultAction resultAction() const { return resultAction_; }

private:
    ResultAction resultAction_;
};

// ============================================================
// MainWindow
// ============================================================
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr)
        : QMainWindow(parent),
          settings_(std::make_unique<XmlSettingsLoader>()) {
        setWindowTitle("Multi-Tab Syntax Editor");
        resize(1100, 700);

        tabs_ = new QTabWidget(this);
        tabs_->setTabsClosable(true);
        tabs_->setMovable(true);
        setCentralWidget(tabs_);

        connect(tabs_, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTabAt);
        connect(tabs_, &QTabWidget::currentChanged, this, [this](int) {
            updateCursorPosition();
            syncOpenDocsSelection();
        });

        setupDocks();
        setupActionsAndMenus();
        setupToolBar();
        setupStatusBar();

        const QString configPath = QCoreApplication::applicationDirPath() + "/settings.xml";
        if (settings_.loadFromFile(configPath)) {
            statusBar()->showMessage("Настройки подсветки загружены из settings.xml", 5000);
        } else {
            statusBar()->showMessage("Предупреждение: не удалось загрузить settings.xml", 5000);
        }
    }

protected:
    void closeEvent(QCloseEvent* event) override {
        QVector<CodeEditor*> modified;
        for (int i = 0; i < tabs_->count(); ++i) {
            if (auto* ed = editorAt(i); ed && ed->document()->isModified()) {
                modified.append(ed);
            }
        }

        if (modified.isEmpty()) {
            event->accept();
            return;
        }

        UnsavedChangesDialog dlg(modified, this);
        dlg.exec();

        if (dlg.resultAction() == UnsavedChangesDialog::SaveAll) {
            for (CodeEditor* ed : modified) {
                if (!saveEditor(ed)) {
                    event->ignore();
                    return;
                }
            }
            event->accept();
        } else if (dlg.resultAction() == UnsavedChangesDialog::DiscardAll) {
            event->accept();
        } else {
            event->ignore();
        }
    }

private slots:
    void newDocument() {
        QString title = QString("Untitled_%1.txt").arg(++untitledCounter_);
        auto* editor = new CodeEditor(title, QString(), tabs_);
        attachEditorSignals(editor);

        int idx = tabs_->addTab(editor, editor->displayTitle());
        tabs_->setCurrentIndex(idx);
        refreshOpenDocsModel();
        statusBar()->showMessage("Создан новый документ " + title, 5000);
    }

    void openFiles() {
        const QStringList paths = QFileDialog::getOpenFileNames(
            this, "Открыть файлы", QDir::homePath(), "Все файлы (*.*)");
        for (const QString& path : paths) {
            openSingleFile(path);
        }
    }

    void saveCurrent() {
        if (auto* ed = currentEditor()) {
            saveEditor(ed);
        }
    }

    void saveCurrentAs() {
        if (auto* ed = currentEditor()) {
            saveEditorAs(ed);
        }
    }

    void saveAll() {
        int savedCount = 0;
        for (int i = 0; i < tabs_->count(); ++i) {
            if (auto* ed = editorAt(i); ed && ed->document()->isModified()) {
                if (saveEditor(ed)) {
                    ++savedCount;
                }
            }
        }
        statusBar()->showMessage(
            QString("Сохранено документов: %1").arg(savedCount), 5000);
    }

    void closeCurrent() {
        int idx = tabs_->currentIndex();
        if (idx >= 0) {
            closeTabAt(idx);
        }
    }

    void closeAll() {
        while (tabs_->count() > 0) {
            if (!closeTabAt(0)) {
                break; // User cancelled
            }
        }
    }

    bool closeTabAt(int index) {
        auto* ed = editorAt(index);
        if (!ed) return true;

        if (ed->document()->isModified()) {
            tabs_->setCurrentIndex(index);
            auto reply = QMessageBox::question(
                this,
                "Сохранение документа",
                QString("Документ «%1» был изменен. Сохранить изменения?").arg(ed->baseTitle()),
                QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);

            if (reply == QMessageBox::Cancel) {
                return false;
            }
            if (reply == QMessageBox::Save && !saveEditor(ed)) {
                return false;
            }
        }

        tabs_->removeTab(index);
        delete ed;
        refreshOpenDocsModel();
        updateCursorPosition();
        return true;
    }

private:
    CodeEditor* editorAt(int index) const {
        return qobject_cast<CodeEditor*>(tabs_->widget(index));
    }

    CodeEditor* currentEditor() const {
        return editorAt(tabs_->currentIndex());
    }

    void setupDocks() {
        // 1. File Explorer Dock (QDockWidget + QFileSystemModel)
        fileExplorerDock_ = new QDockWidget("Проводник", this);
        fileSystemModel_ = new QFileSystemModel(this);
        fileSystemModel_->setRootPath(QDir::homePath());

        auto* treeView = new QTreeView(fileExplorerDock_);
        treeView->setModel(fileSystemModel_);
        treeView->setRootIndex(fileSystemModel_->index(QDir::currentPath()));
        treeView->hideColumn(1);
        treeView->hideColumn(2);
        treeView->hideColumn(3);

        connect(treeView, &QTreeView::doubleClicked, this, [this](const QModelIndex& idx) {
            if (!fileSystemModel_->isDir(idx)) {
                openSingleFile(fileSystemModel_->filePath(idx));
            }
        });

        fileExplorerDock_->setWidget(treeView);
        addDockWidget(Qt::LeftDockWidgetArea, fileExplorerDock_);

        // 2. Open Documents Dock (QDockWidget + QStringListModel)
        openDocsDock_ = new QDockWidget("Открытые документы", this);
        openDocsModel_ = new QStringListModel(this);
        openDocsView_ = new QListView(openDocsDock_);
        openDocsView_->setModel(openDocsModel_);
        openDocsView_->setEditTriggers(QAbstractItemView::NoEditTriggers);

        connect(openDocsView_, &QListView::clicked, this, [this](const QModelIndex& idx) {
            if (idx.isValid() && idx.row() < tabs_->count()) {
                tabs_->setCurrentIndex(idx.row());
            }
        });

        openDocsDock_->setWidget(openDocsView_);
        addDockWidget(Qt::RightDockWidgetArea, openDocsDock_);
    }

    void setupActionsAndMenus() {
        // --- Файл ---
        QMenu* fileMenu = menuBar()->addMenu("&Файл");

        newAct_ = fileMenu->addAction(QIcon(":/icons/new.xpm"), "&Новый", this, &MainWindow::newDocument);
        newAct_->setShortcut(QKeySequence::New);

        openAct_ = fileMenu->addAction(QIcon(":/icons/open.xpm"), "&Открыть...", this, &MainWindow::openFiles);
        openAct_->setShortcut(QKeySequence::Open);

        saveAct_ = fileMenu->addAction(QIcon(":/icons/save.xpm"), "&Сохранить", this, &MainWindow::saveCurrent);
        saveAct_->setShortcut(QKeySequence::Save);

        QAction* saveAsAct = fileMenu->addAction("Сохранить &как...", this, &MainWindow::saveCurrentAs);
        saveAsAct->setShortcut(QKeySequence::SaveAs);

        saveAllAct_ = fileMenu->addAction(QIcon(":/icons/save_all.xpm"), "Сохранить &все", this, &MainWindow::saveAll);
        saveAllAct_->setShortcut(QKeySequence("Ctrl+Shift+S"));

        fileMenu->addSeparator();

        QAction* closeAct = fileMenu->addAction("&Закрыть", this, &MainWindow::closeCurrent);
        closeAct->setShortcut(QKeySequence::Close);

        QAction* closeAllAct = fileMenu->addAction("Закрыть вс&е", this, &MainWindow::closeAll);
        closeAllAct->setShortcut(QKeySequence("Ctrl+Shift+W"));

        fileMenu->addSeparator();

        QAction* exitAct = fileMenu->addAction("В&ыход", this, &QWidget::close);
        exitAct->setShortcut(QKeySequence::Quit);

        // --- Правка ---
        QMenu* editMenu = menuBar()->addMenu("&Правка");

        QAction* cutAct = editMenu->addAction("&Вырезать", this, [this]() {
            if (auto* ed = currentEditor()) ed->cut();
        });
        cutAct->setShortcut(QKeySequence::Cut);

        QAction* copyAct = editMenu->addAction("&Копировать", this, [this]() {
            if (auto* ed = currentEditor()) ed->copy();
        });
        copyAct->setShortcut(QKeySequence::Copy);

        QAction* pasteAct = editMenu->addAction("В&ставить", this, [this]() {
            if (auto* ed = currentEditor()) ed->paste();
        });
        pasteAct->setShortcut(QKeySequence::Paste);

        editMenu->addSeparator();

        QAction* selectAllAct = editMenu->addAction("Выделить вс&е", this, [this]() {
            if (auto* ed = currentEditor()) ed->selectAll();
        });
        selectAllAct->setShortcut(QKeySequence::SelectAll);

        // --- Вид ---
        QMenu* viewMenu = menuBar()->addMenu("&Вид");

        QAction* toggleExplorerAct = fileExplorerDock_->toggleViewAction();
        toggleExplorerAct->setText("Показать проводник");
        toggleExplorerAct->setShortcut(QKeySequence("Ctrl+E"));
        viewMenu->addAction(toggleExplorerAct);

        QAction* toggleOpenDocsAct = openDocsDock_->toggleViewAction();
        toggleOpenDocsAct->setText("Показать обозреватель открытых документов");
        toggleOpenDocsAct->setShortcut(QKeySequence("Ctrl+D"));
        viewMenu->addAction(toggleOpenDocsAct);
    }

    void setupToolBar() {
        QToolBar* tb = addToolBar("Основные действия");
        tb->addAction(newAct_);
        tb->addAction(openAct_);
        tb->addAction(saveAct_);
        tb->addAction(saveAllAct_);
    }

    void setupStatusBar() {
        cursorPosLabel_ = new QLabel("Строка: -, Столбец: -", this);
        statusBar()->addPermanentWidget(cursorPosLabel_);
    }

    void attachEditorSignals(CodeEditor* editor) {
        connect(editor->document(), &QTextDocument::modificationChanged, this, [this, editor](bool) {
            int idx = tabs_->indexOf(editor);
            if (idx >= 0) {
                tabs_->setTabText(idx, editor->displayTitle());
                refreshOpenDocsModel();
            }
        });

        connect(editor, &QPlainTextEdit::cursorPositionChanged, this, &MainWindow::updateCursorPosition);
    }

    void applySyntaxHighlighting(CodeEditor* editor, const QString& path) {
        const QFileInfo info(path);
        const SyntaxDefinition* syntax = settings_.findByExtension(info.suffix());
        if (syntax != nullptr) {
            new DynamicHighlighter(editor->document(), syntax->rules);
        }
    }

    void openSingleFile(const QString& path) {
        const QString canonical = QFileInfo(path).absoluteFilePath();

        // If already open, just focus its tab
        for (int i = 0; i < tabs_->count(); ++i) {
            if (auto* ed = editorAt(i); ed && ed->filePath() == canonical) {
                tabs_->setCurrentIndex(i);
                return;
            }
        }

        QFile file(canonical);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QMessageBox::critical(this, "Ошибка открытия файла",
                                  QString("Не удалось открыть файл:\n%1\nПричина: %2")
                                      .arg(canonical, file.errorString()));
            return;
        }

        auto* editor = new CodeEditor(QFileInfo(canonical).fileName(), canonical, tabs_);
        QTextStream in(&file);
        editor->setPlainText(in.readAll());
        editor->document()->setModified(false);

        applySyntaxHighlighting(editor, canonical);
        attachEditorSignals(editor);

        int idx = tabs_->addTab(editor, editor->displayTitle());
        tabs_->setCurrentIndex(idx);
        refreshOpenDocsModel();

        statusBar()->showMessage(
            QString("Документ %1 открыт").arg(editor->baseTitle()), 5000);
    }

    bool saveEditor(CodeEditor* editor) {
        if (editor->isUntitled()) {
            return saveEditorAs(editor);
        }
        return writeEditorToFile(editor, editor->filePath());
    }

    bool saveEditorAs(CodeEditor* editor) {
        QString defaultPath = editor->isUntitled()
                                  ? QDir::homePath() + "/" + editor->baseTitle()
                                  : editor->filePath();

        QString path = QFileDialog::getSaveFileName(
            this, "Сохранить документ как", defaultPath, "Все файлы (*.*)");
        if (path.isEmpty()) {
            return false;
        }

        if (!writeEditorToFile(editor, path)) {
            return false;
        }

        editor->setFilePath(QFileInfo(path).absoluteFilePath());
        applySyntaxHighlighting(editor, path);

        int idx = tabs_->indexOf(editor);
        if (idx >= 0) {
            tabs_->setTabText(idx, editor->displayTitle());
        }
        refreshOpenDocsModel();
        return true;
    }

    bool writeEditorToFile(CodeEditor* editor, const QString& path) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
            QMessageBox::critical(this, "Ошибка сохранения",
                                  QString("Не удалось сохранить файл:\n%1\nПричина: %2")
                                      .arg(path, file.errorString()));
            return false;
        }

        QTextStream out(&file);
        out << editor->toPlainText();
        file.close();

        editor->document()->setModified(false);

        const QFileInfo info(path);
        statusBar()->showMessage(
            QString("Документ %1 сохранен в каталоге %2")
                .arg(info.fileName(), info.absolutePath()),
            5000);
        return true;
    }

    void refreshOpenDocsModel() {
        QStringList names;
        for (int i = 0; i < tabs_->count(); ++i) {
            if (auto* ed = editorAt(i)) {
                names << ed->displayTitle();
            }
        }
        openDocsModel_->setStringList(names);
        syncOpenDocsSelection();
    }

    void syncOpenDocsSelection() {
        int idx = tabs_->currentIndex();
        if (idx >= 0 && idx < openDocsModel_->rowCount()) {
            openDocsView_->setCurrentIndex(openDocsModel_->index(idx, 0));
        }
    }

    void updateCursorPosition() {
        auto* ed = currentEditor();
        if (!ed) {
            cursorPosLabel_->setText("Строка: -, Столбец: -");
            return;
        }
        QTextCursor cursor = ed->textCursor();
        int line = cursor.blockNumber() + 1;
        int col = cursor.positionInBlock() + 1;
        cursorPosLabel_->setText(QString("Строка: %1, Столбец: %2").arg(line).arg(col));
    }

    QTabWidget* tabs_;
    SettingsManager settings_;

    QDockWidget* fileExplorerDock_;
    QFileSystemModel* fileSystemModel_;

    QDockWidget* openDocsDock_;
    QStringListModel* openDocsModel_;
    QListView* openDocsView_;

    QAction* newAct_;
    QAction* openAct_;
    QAction* saveAct_;
    QAction* saveAllAct_;

    QLabel* cursorPosLabel_;
    int untitledCounter_ = 0;
};

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    MainWindow window;
    window.show();
    return app.exec();
}

#include "main.moc"
