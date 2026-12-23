#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <cfloat>
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cstring>
#include <vector>
#include <string>
#include <filesystem>
#include <sstream>
#include <regex>
#include <chrono>
#include <iomanip>
#include "storage/Database.hpp"
#include "ast/Statement.hpp"
#include "gui/Utils.hpp"

// Flex / Bison declaration to connect the parser with cpp
extern int yyparse();                                       // fucntion taht starts the parsing process
extern void yyrestart(FILE*);                               // function that resets the lexer state
typedef struct yy_buffer_state *YY_BUFFER_STATE;            // Flex type for handling the buffers
extern YY_BUFFER_STATE yy_scan_string(const char * str);    // tells Flex to read from the string not a file
extern void yy_delete_buffer(YY_BUFFER_STATE buffer);       // cleans up the memory used by string buffer
extern std::vector<Statement*> root_statements;             // global vector where Bison stores parsed SQL object (AST)
extern int yylineno;

// global data structures
std::string getDatabasePath() {
    const char* homeDir = std::getenv("HOME");
    if (!homeDir) return "database.bin";
    std::string sqwDir = std::string(homeDir) + "/.sqW";
    std::filesystem::create_directories(sqwDir);
    return sqwDir + "/database.bin";
}

const std::string DB_FILENAME = getDatabasePath();
Database db("test_database");
std::vector<std::vector<std::string>> gui_results;
std::vector<std::string> gui_headers;
std::string gui_error = "";
std::vector<std::string> gui_log;

// method that executes the ast statement
void executeSQL(const char* input) {
    gui_error = "";
    gui_results.clear();
    gui_headers.clear();
    gui_log.push_back("Executing: " + std::string(input));
    // clearing vector before next query
    root_statements.clear();

    yylineno = 1;

    // thsi creates a temporary buffer that allows Flex to read a string we wyped in the console in GUI
    YY_BUFFER_STATE buffer = yy_scan_string(input);
    if (yyparse() == 0) { // yyparse() function returs 0 when the SQL query is correct
        for (auto* stmt : root_statements) {
            if (stmt) {
                stmt->execute();
                delete stmt;
            }
        }
        root_statements.clear();
    } else {
        /* ignore */
    }
    yy_delete_buffer(buffer);
}

int main(int argc, char** argv) {
    try {
        if (std::filesystem::exists(DB_FILENAME)) {
            db.loadFromFile(DB_FILENAME);
        }
    } catch (...) {}

    bool use_gui = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--gui") use_gui = true;
    }
    // CLI version
    if (!use_gui){
        Utils::runCLI();
        db.saveToFile(DB_FILENAME);
        return 0;
    }

    // Window initializion GLFW (common features such as version, core profile)
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE); // required for macOS

    // setting up the window with modern title
    GLFWwindow* window = glfwCreateWindow(1360, 780, "sqW - SQL Database Studio", NULL, NULL);
    if (!window) {
        glfwTerminate();
        return 1;
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    // Initialize ImGui
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    // Apply modern developer theme
    Utils::applyModernTheme();

    ImGuiIO& io = ImGui::GetIO();
    // Load crisp TrueType monospace font across macOS, Windows, and Linux
    const char* fontCandidates[] = {
        // macOS
        "/System/Library/Fonts/SFNSMono.ttf",
        "/System/Library/Fonts/Menlo.ttc",
        "/System/Library/Fonts/Monaco.ttf",
        // Windows
        "C:\\Windows\\Fonts\\consola.ttf",
        "C:\\Windows\\Fonts\\segoeui.ttf",
        // Linux
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/ubuntu/UbuntuMono-R.ttf"
    };
    bool fontLoaded = false;
    for (const char* path : fontCandidates) {
        if (std::filesystem::exists(path)) {
            ImFont* f = io.Fonts->AddFontFromFileTTF(path, 16.0f);
            if (f) {
                fontLoaded = true;
                break;
            }
        }
    }
    if (!fontLoaded) {
        io.FontGlobalScale = 1.25f;
    }

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 150");

    struct QueryTab {
        int id = 1;
        std::string title = "Query 1";
        char sqlInput[10024] = "";
        std::vector<std::string> headers;
        std::vector<std::vector<std::string>> results;
        std::string error;
        double lastExecTimeMs = 0.0;
        int lastRowCount = 0;
        bool hasExecuted = false;
        bool open = true;
    };

    std::vector<QueryTab> queryTabs;
    queryTabs.push_back(QueryTab{});
    int nextTabId = 2;
    int activeTabId = 1;
    int pendingSelectTabId = -1;

    // Rename modal state
    int renameTabId = -1;
    char renameBuf[128] = "";
    bool openRenameModal = false;

    char table_filter[128] = "";
    std::string saveStatusMsg = "";

    auto findTabById = [&](int id) -> QueryTab* {
        for (auto& t : queryTabs) {
            if (t.id == id) return &t;
        }
        return queryTabs.empty() ? nullptr : &queryTabs[0];
    };

    auto runQueryInTab = [&](QueryTab& tab) {
        if (strlen(tab.sqlInput) == 0) return;
        auto tStart = std::chrono::high_resolution_clock::now();
        executeSQL(tab.sqlInput);
        auto tEnd = std::chrono::high_resolution_clock::now();
        tab.lastExecTimeMs = std::chrono::duration<double, std::milli>(tEnd - tStart).count();
        tab.headers = gui_headers;
        tab.results = gui_results;
        tab.error = gui_error;
        tab.lastRowCount = (int)tab.results.size();
        tab.hasExecuted = true;
        saveStatusMsg = "";
    };

    auto createNewTab = [&](const std::string& customTitle = "", const std::string& initialSql = "", bool runNow = false) -> int {
        QueryTab newTab;
        newTab.id = nextTabId++;
        newTab.title = customTitle.empty() ? ("Query " + std::to_string(newTab.id)) : customTitle;
        if (!initialSql.empty()) {
            strncpy(newTab.sqlInput, initialSql.c_str(), sizeof(newTab.sqlInput) - 1);
            newTab.sqlInput[sizeof(newTab.sqlInput) - 1] = '\0';
        }
        if (runNow && !initialSql.empty()) {
            runQueryInTab(newTab);
        }
        int createdId = newTab.id;
        queryTabs.push_back(std::move(newTab));
        activeTabId = createdId;
        pendingSelectTabId = createdId;
        return createdId;
    };

    static int currentThemeIdx = 0;
    const char* themeNames[] = {
        "Modern Dark",
        "Classic Light",
        "Warm Amber",
        "Midnight Purple"
    };

    // MAIN CONSOLE loop
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // Global shortcut: Cmd+T / Ctrl+T opens a new Query Tab
        bool globalCtrl = io.KeyCtrl || io.KeySuper;
        if (globalCtrl && ImGui::IsKeyPressed(ImGuiKey_T, false) && !ImGui::IsPopupOpen("Rename Query Tab")) {
            createNewTab();
        }

        // Main fullscreen window
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 12.0f));
        ImGui::Begin("MainLayout", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                            ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

        const Utils::ThemeColors& tc = Utils::getCurrentThemeColors();
        const ImGuiStyle& style = ImGui::GetStyle();

        // TOP HEADER BAR
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(tc.brand, "sqW");
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::TextColored(tc.subtext, "Database:");
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::Text("%s", db.getName().c_str());
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextColored(tc.statusOk, "Connected");
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextColored(tc.subtext, "| Theme:");
        ImGui::SameLine(0.0f, 8.0f);

        float comboWidth = ImGui::CalcTextSize("Midnight Purple").x + ImGui::GetFrameHeight() + style.FramePadding.x * 2.0f + 10.0f;
        ImGui::SetNextItemWidth(comboWidth);
        if (ImGui::Combo("##ThemeSelector", &currentThemeIdx, themeNames, IM_ARRAYSIZE(themeNames))) {
            Utils::applyTheme(static_cast<Utils::Theme>(currentThemeIdx));
        }

        // Top-right template shortcuts (dynamically measured to always stay inside the window)
        const float btnPad = style.FramePadding.x * 2.0f;
        const float btnGap = 8.0f;
        const float wSelect = ImGui::CalcTextSize("+ SELECT", nullptr, true).x + btnPad;
        const float wInsert = ImGui::CalcTextSize("+ INSERT", nullptr, true).x + btnPad;
        const float wCreate = ImGui::CalcTextSize("+ CREATE", nullptr, true).x + btnPad;
        const float wClear  = ImGui::CalcTextSize("Clear Editor", nullptr, true).x + btnPad;
        const float totalBtnsWidth = wSelect + wInsert + wCreate + wClear + (btnGap * 3.0f);

        float rightContentEdge = ImGui::GetWindowWidth() - style.WindowPadding.x - 6.0f;
        float rightStartX = rightContentEdge - totalBtnsWidth;
        if (rightStartX > ImGui::GetCursorPosX() + 12.0f) {
            ImGui::SameLine(rightStartX);
        } else {
            ImGui::SameLine(0.0f, 12.0f);
        }

        if (ImGui::Button("+ SELECT", ImVec2(wSelect, 0))) {
            if (QueryTab* tab = findTabById(activeTabId)) {
                auto names = db.getTableNames();
                std::string sampleTable = names.empty() ? "table_name" : names[0];
                std::string q = "SELECT * FROM " + sampleTable + " LIMIT 10;";
                strncpy(tab->sqlInput, q.c_str(), sizeof(tab->sqlInput) - 1);
                tab->sqlInput[sizeof(tab->sqlInput) - 1] = '\0';
                pendingSelectTabId = tab->id;
            }
        }
        ImGui::SameLine(0.0f, btnGap);
        if (ImGui::Button("+ INSERT", ImVec2(wInsert, 0))) {
            if (QueryTab* tab = findTabById(activeTabId)) {
                auto names = db.getTableNames();
                std::string sampleTable = names.empty() ? "table_name" : names[0];
                std::string q = "INSERT INTO " + sampleTable + " VALUES (...);";
                strncpy(tab->sqlInput, q.c_str(), sizeof(tab->sqlInput) - 1);
                tab->sqlInput[sizeof(tab->sqlInput) - 1] = '\0';
                pendingSelectTabId = tab->id;
            }
        }
        ImGui::SameLine(0.0f, btnGap);
        if (ImGui::Button("+ CREATE", ImVec2(wCreate, 0))) {
            if (QueryTab* tab = findTabById(activeTabId)) {
                std::string q = "CREATE TABLE new_table (id INT, name STRING, score DOUBLE);";
                strncpy(tab->sqlInput, q.c_str(), sizeof(tab->sqlInput) - 1);
                tab->sqlInput[sizeof(tab->sqlInput) - 1] = '\0';
                pendingSelectTabId = tab->id;
            }
        }
        ImGui::SameLine(0.0f, btnGap);
        if (ImGui::Button("Clear Editor", ImVec2(wClear, 0))) {
            if (QueryTab* tab = findTabById(activeTabId)) {
                memset(tab->sqlInput, 0, sizeof(tab->sqlInput));
                pendingSelectTabId = tab->id;
            }
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        // SPLIT INTO TWO MAIN PANELS
        ImGui::Columns(2, "MainColumns", true);
        ImGui::SetColumnWidth(0, io.DisplaySize.x * 0.73f);

        // LEFT PANEL: MULTI-TAB WORKSPACE (QUERY TABS + '+' + EXECUTION HISTORY)
        ImGui::BeginChild("WorkspaceChild", ImVec2(0, 0), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

        bool deferredAddTab = false;
        int deferredDuplicateIdx = -1;
        int deferredCloseOtherId = -1;
        int deferredCloseRightOfIdx = -1;
        int deferredScrollDir = 0;

        // Estimate whether tabs exceed available width so we show clean '<' '>' buttons only when needed
        float availTabBarW = ImGui::GetContentRegionAvail().x;
        float estTabsW = 36.0f /* dropdown */ + 36.0f /* '+' */ +
                         (ImGui::CalcTextSize("Execution History").x + style.FramePadding.x * 2.0f) +
                         style.ItemInnerSpacing.x * 3.0f;
        for (const auto& t : queryTabs) {
            float closeW = (queryTabs.size() > 1) ? (ImGui::GetFontSize() + style.ItemInnerSpacing.x) : 0.0f;
            estTabsW += ImGui::CalcTextSize(t.title.c_str()).x + style.FramePadding.x * 2.0f + closeW + style.ItemInnerSpacing.x;
        }
        bool showScrollButtons = (estTabsW > availTabBarW) && (queryTabs.size() > 1);

        ImGuiTabBarFlags tabBarFlags =
            ImGuiTabBarFlags_Reorderable |
            ImGuiTabBarFlags_AutoSelectNewTabs |
            ImGuiTabBarFlags_NoTabListScrollingButtons |
            ImGuiTabBarFlags_FittingPolicyScroll;

        if (ImGui::BeginTabBar("MainTabs", tabBarFlags)) {
            // Leading tab-list dropdown button with exact tab spacing and crisp vector arrow
            if (ImGui::TabItemButton("  ##TabListDropdown", ImGuiTabItemFlags_Leading | ImGuiTabItemFlags_NoReorder | ImGuiTabItemFlags_NoTooltip)) {
                ImGui::OpenPopup("AllTabsPopup");
            }
            {
                ImVec2 bMin = ImGui::GetItemRectMin();
                ImVec2 bMax = ImGui::GetItemRectMax();
                ImVec2 center((bMin.x + bMax.x) * 0.5f, (bMin.y + bMax.y) * 0.5f);
                float halfW = 4.5f;
                float halfH = 3.0f;
                ImU32 arrowCol = ImGui::GetColorU32(ImGuiCol_Text, 0.75f);
                ImGui::GetWindowDrawList()->AddTriangleFilled(
                    ImVec2(center.x - halfW, center.y - halfH),
                    ImVec2(center.x + halfW, center.y - halfH),
                    ImVec2(center.x,         center.y + halfH + 1.0f),
                    arrowCol
                );
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("All Open Tabs (%d)", (int)queryTabs.size());
                }
                ImGui::SetNextWindowPos(ImVec2(bMin.x, bMax.y + 4.0f), ImGuiCond_Appearing);
                if (ImGui::BeginPopup("AllTabsPopup")) {
                    for (const auto& t : queryTabs) {
                        bool isCurrent = (t.id == activeTabId);
                        std::string itemLbl = t.title + "##pick_" + std::to_string(t.id);
                        if (ImGui::Selectable(itemLbl.c_str(), isCurrent)) {
                            activeTabId = t.id;
                            pendingSelectTabId = t.id;
                        }
                    }
                    ImGui::EndPopup();
                }
            }

            // Render all Query & Results tabs
            for (size_t tIdx = 0; tIdx < queryTabs.size(); ++tIdx) {
                QueryTab& tab = queryTabs[tIdx];

                ImGuiTabItemFlags itemFlags = ImGuiTabItemFlags_None;
                if (pendingSelectTabId == tab.id) {
                    itemFlags |= ImGuiTabItemFlags_SetSelected;
                    pendingSelectTabId = -1;
                }

                // Stable internal ImGui ID via '###' so renaming never resets tab state
                std::string tabLabel = tab.title + "###QueryTab" + std::to_string(tab.id);
                bool* pOpen = (queryTabs.size() > 1) ? &tab.open : nullptr;

                bool tabActive = ImGui::BeginTabItem(tabLabel.c_str(), pOpen, itemFlags);

                // Right-click context menu on tab header (works even on inactive tabs!)
                std::string ctxId = "TabContextMenu_" + std::to_string(tab.id);
                if (ImGui::BeginPopupContextItem(ctxId.c_str())) {
                    if (ImGui::MenuItem("Rename Tab...")) {
                        renameTabId = tab.id;
                        strncpy(renameBuf, tab.title.c_str(), sizeof(renameBuf) - 1);
                        renameBuf[sizeof(renameBuf) - 1] = '\0';
                        openRenameModal = true;
                    }
                    if (ImGui::MenuItem("Duplicate Tab")) {
                        deferredDuplicateIdx = (int)tIdx;
                    }
                    if (ImGui::MenuItem("Clear Query & Results")) {
                        memset(tab.sqlInput, 0, sizeof(tab.sqlInput));
                        tab.headers.clear();
                        tab.results.clear();
                        tab.error.clear();
                        tab.hasExecuted = false;
                        tab.lastRowCount = 0;
                    }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Close Tab", nullptr, false, queryTabs.size() > 1)) {
                        tab.open = false;
                    }
                    if (ImGui::MenuItem("Close Other Tabs", nullptr, false, queryTabs.size() > 1)) {
                        deferredCloseOtherId = tab.id;
                    }
                    if (ImGui::MenuItem("Close Tabs to the Right", nullptr, false, tIdx + 1 < queryTabs.size())) {
                        deferredCloseRightOfIdx = (int)tIdx;
                    }
                    ImGui::EndPopup();
                }

                if (tabActive) {
                    activeTabId = tab.id;
                    ImGui::Spacing();
                    ImGui::TextColored(tc.subtext, "SQL Query Input (Cmd+Enter to execute, Cmd+T for new tab):");

                    // Execute shortcut checking
                    bool ctrl_pressed = io.KeyCtrl || io.KeySuper;
                    bool enter_pressed = ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
                    bool shortcut_pressed = ctrl_pressed && enter_pressed;

                    float input_height = std::min(150.0f, io.DisplaySize.y * 0.22f);
                    std::string editorId = "##query_" + std::to_string(tab.id);
                    ImGui::InputTextMultiline(editorId.c_str(), tab.sqlInput, IM_ARRAYSIZE(tab.sqlInput),
                                              ImVec2(-FLT_MIN, input_height),
                                              ImGuiInputTextFlags_AllowTabInput);
                    bool is_input_focused = ImGui::IsItemFocused();

                    // Run Query Button (Accent Color)
                    ImGui::Spacing();
                    ImGui::PushStyleColor(ImGuiCol_Button, tc.accent);
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, tc.accentHovered);
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, tc.accentActive);
                    ImGui::PushStyleColor(ImGuiCol_Text, tc.executeBtnText);

                    std::string execBtnLabel = "Execute Query (Cmd+Enter)##exec_" + std::to_string(tab.id);
                    bool executeTriggered = ImGui::Button(execBtnLabel.c_str(), ImVec2(-FLT_MIN, 32)) || (is_input_focused && shortcut_pressed);
                    ImGui::PopStyleColor(4);

                    if (executeTriggered && strlen(tab.sqlInput) > 0) {
                        runQueryInTab(tab);
                        ImGui::SetKeyboardFocusHere(-1);
                    }

                    // STATUS BAR
                    ImGui::Spacing();
                    ImGui::Separator();
                    ImGui::AlignTextToFramePadding();
                    if (tab.hasExecuted) {
                        if (!tab.error.empty()) {
                            ImGui::TextColored(tc.statusErr, "Error: %s", tab.error.c_str());
                        } else {
                            ImGui::TextColored(tc.statusOk, "Success: %d rows returned", tab.lastRowCount);
                            ImGui::SameLine();
                            ImGui::TextDisabled("(%.2f ms)", tab.lastExecTimeMs);
                        }
                    } else {
                        ImGui::TextDisabled("Ready for SQL queries.");
                    }

                    // CSV Export button on the right
                    if (!tab.results.empty() && !tab.headers.empty()) {
                        float csvBtnW = ImGui::CalcTextSize("Copy as CSV").x + style.FramePadding.x * 2.0f;
                        float csvStartX = ImGui::GetWindowContentRegionMax().x - csvBtnW;
                        if (csvStartX > ImGui::GetCursorPosX() + 10.0f) {
                            ImGui::SameLine(csvStartX);
                        } else {
                            ImGui::SameLine();
                        }
                        std::string csvBtnId = "Copy as CSV##csv_" + std::to_string(tab.id);
                        if (ImGui::Button(csvBtnId.c_str())) {
                            std::string csv;
                            for (size_t i = 0; i < tab.headers.size(); ++i) {
                                csv += tab.headers[i] + (i + 1 < tab.headers.size() ? "," : "\n");
                            }
                            for (const auto& row : tab.results) {
                                for (size_t i = 0; i < row.size(); ++i) {
                                    csv += row[i] + (i + 1 < row.size() ? "," : "\n");
                                }
                            }
                            ImGui::SetClipboardText(csv.c_str());
                        }
                    }

                    // TABLE RESULTS VIEW
                    ImGui::Spacing();
                    if (!tab.headers.empty()) {
                        std::string tableId = "ResultsTable_" + std::to_string(tab.id);
                        if (ImGui::BeginTable(tableId.c_str(), (int)tab.headers.size(),
                                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY,
                                              ImVec2(0, -8.0f))) {
                            for (const auto& h : tab.headers) {
                                ImGui::TableSetupColumn(h.c_str(), ImGuiTableColumnFlags_WidthStretch);
                            }
                            ImGui::TableHeadersRow();

                            for (const auto& row : tab.results) {
                                ImGui::TableNextRow();
                                for (const auto& cell : row) {
                                    ImGui::TableNextColumn();
                                    if (cell == "NULL" || cell == "null") {
                                        ImGui::TextColored(tc.subtext, "[NULL]");
                                    } else {
                                        ImGui::TextUnformatted(cell.c_str());
                                    }
                                }
                            }
                            ImGui::EndTable();
                        }
                    } else {
                        ImGui::TextDisabled("No table results to display yet.");
                    }

                    ImGui::EndTabItem();
                }
            }

            // '+' Button to add a new Query Tab (placed before Execution History on the right)
            if (ImGui::TabItemButton("+", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip | ImGuiTabItemFlags_NoReorder)) {
                deferredAddTab = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("New Query Tab (Cmd+T)");
            }

            // EXECUTION HISTORY LOG (always pinned on the far right)
            if (ImGui::BeginTabItem("Execution History", nullptr, ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoReorder)) {
                ImGui::Spacing();
                if (ImGui::Button("Clear History")) {
                    gui_log.clear();
                }
                ImGui::SameLine();
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("(Click any previous query to load it into the active query tab)");
                ImGui::Separator();

                ImGui::BeginChild("LogRegion", ImVec2(0, -FLT_MIN), true);
                for (int i = (int)gui_log.size() - 1; i >= 0; --i) {
                    const auto& log_line = gui_log[i];
                    if (log_line.find("Executing:") != std::string::npos) {
                        std::string queryText = log_line.substr(11);
                        std::string label = "> " + queryText + "##" + std::to_string(i);

                        if (ImGui::Selectable(label.c_str(), false)) {
                            if (QueryTab* tab = findTabById(activeTabId)) {
                                strncpy(tab->sqlInput, queryText.c_str(), sizeof(tab->sqlInput) - 1);
                                tab->sqlInput[sizeof(tab->sqlInput) - 1] = '\0';
                                pendingSelectTabId = tab->id;
                            }
                        }
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("Click to load into active tab: %s", queryText.c_str());
                        }
                    } else if (log_line.find("Error") != std::string::npos) {
                        ImGui::TextColored(tc.statusErr, "[Error] %s", log_line.c_str());
                    } else {
                        ImGui::TextColored(tc.statusOk, "[OK] %s", log_line.c_str());
                    }
                    ImGui::Separator();
                }
                ImGui::EndChild();

                ImGui::EndTabItem();
            }

            // Custom spaced '<' and '>' scroll buttons when tabs overflow (exact same spacing & style as tabs)
            if (showScrollButtons) {
                if (ImGui::TabItemButton("  ##TabScrollLeft", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoReorder | ImGuiTabItemFlags_NoTooltip)) {
                    deferredScrollDir = -1;
                }
                {
                    ImVec2 bMin = ImGui::GetItemRectMin();
                    ImVec2 bMax = ImGui::GetItemRectMax();
                    ImVec2 c((bMin.x + bMax.x) * 0.5f, (bMin.y + bMax.y) * 0.5f);
                    ImU32 col = ImGui::GetColorU32(ImGuiCol_Text, 0.75f);
                    ImGui::GetWindowDrawList()->AddTriangleFilled(
                        ImVec2(c.x + 3.0f, c.y - 4.5f),
                        ImVec2(c.x + 3.0f, c.y + 4.5f),
                        ImVec2(c.x - 3.5f, c.y),
                        col
                    );
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Previous Tab");
                }

                if (ImGui::TabItemButton("  ##TabScrollRight", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoReorder | ImGuiTabItemFlags_NoTooltip)) {
                    deferredScrollDir = +1;
                }
                {
                    ImVec2 bMin = ImGui::GetItemRectMin();
                    ImVec2 bMax = ImGui::GetItemRectMax();
                    ImVec2 c((bMin.x + bMax.x) * 0.5f, (bMin.y + bMax.y) * 0.5f);
                    ImU32 col = ImGui::GetColorU32(ImGuiCol_Text, 0.75f);
                    ImGui::GetWindowDrawList()->AddTriangleFilled(
                        ImVec2(c.x - 3.0f, c.y - 4.5f),
                        ImVec2(c.x - 3.0f, c.y + 4.5f),
                        ImVec2(c.x + 3.5f, c.y),
                        col
                    );
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Next Tab");
                }
            }

            ImGui::EndTabBar();
        }

        // Apply deferred tab scroll navigation
        if (deferredScrollDir != 0 && !queryTabs.empty()) {
            int curIdx = 0;
            for (int i = 0; i < (int)queryTabs.size(); ++i) {
                if (queryTabs[i].id == activeTabId) { curIdx = i; break; }
            }
            int targetIdx = std::clamp(curIdx + deferredScrollDir, 0, (int)queryTabs.size() - 1);
            activeTabId = queryTabs[targetIdx].id;
            pendingSelectTabId = activeTabId;
        }

        // Apply deferred tab mutations safely outside the tab loop
        if (deferredDuplicateIdx >= 0 && deferredDuplicateIdx < (int)queryTabs.size()) {
            QueryTab copy = queryTabs[deferredDuplicateIdx];
            copy.id = nextTabId++;
            copy.title = copy.title + " (copy)";
            copy.open = true;
            int newId = copy.id;
            queryTabs.insert(queryTabs.begin() + deferredDuplicateIdx + 1, std::move(copy));
            activeTabId = newId;
            pendingSelectTabId = newId;
        }
        if (deferredCloseOtherId != -1) {
            queryTabs.erase(
                std::remove_if(queryTabs.begin(), queryTabs.end(),
                               [&](const QueryTab& t) { return t.id != deferredCloseOtherId; }),
                queryTabs.end());
            activeTabId = deferredCloseOtherId;
            pendingSelectTabId = deferredCloseOtherId;
        }
        if (deferredCloseRightOfIdx >= 0 && deferredCloseRightOfIdx + 1 < (int)queryTabs.size()) {
            queryTabs.erase(queryTabs.begin() + deferredCloseRightOfIdx + 1, queryTabs.end());
        }
        if (deferredAddTab) {
            createNewTab();
        }

        // Remove any tabs closed via their 'x' button or context menu (always keep at least 1 tab)
        for (size_t i = 0; i < queryTabs.size(); ) {
            if (!queryTabs[i].open && queryTabs.size() > 1) {
                bool wasActive = (queryTabs[i].id == activeTabId);
                queryTabs.erase(queryTabs.begin() + i);
                if (wasActive && !queryTabs.empty()) {
                    size_t nextIdx = (i > 0) ? (i - 1) : 0;
                    activeTabId = queryTabs[nextIdx].id;
                    pendingSelectTabId = activeTabId;
                }
            } else {
                queryTabs[i].open = true;
                ++i;
            }
        }

        // Rename Tab Modal Popup
        if (openRenameModal) {
            ImGui::OpenPopup("Rename Query Tab");
            openRenameModal = false;
        }
        ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (ImGui::BeginPopupModal("Rename Query Tab", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Enter new tab name:");
            if (ImGui::IsWindowAppearing()) {
                ImGui::SetKeyboardFocusHere();
            }
            bool submitted = ImGui::InputText("##rename_input", renameBuf, sizeof(renameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::Spacing();
            if (ImGui::Button("OK", ImVec2(100, 0)) || submitted) {
                std::string newName(renameBuf);
                if (!newName.empty()) {
                    if (QueryTab* tab = findTabById(renameTabId)) {
                        tab->title = newName;
                    }
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        ImGui::EndChild(); // WorkspaceChild

        // RIGHT PANEL: DATABASE SCHEMA BROWSER
        ImGui::NextColumn();
        ImGui::BeginChild("SchemaBrowser", ImVec2(0, 0), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(tc.brand, "DATABASE SCHEMA");
        auto tableNames = db.getTableNames();
        ImGui::TextDisabled("Tables in database: %d", (int)tableNames.size());
        ImGui::Spacing();

        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##filter", "Search tables...", table_filter, sizeof(table_filter));
        ImGui::Separator();

        // Calculate bottom buttons area height dynamically with comfortable padding
        float bottomAreaHeight = 110.0f;
        if (!saveStatusMsg.empty()) bottomAreaHeight += 24.0f;

        ImGui::BeginChild("TablesList", ImVec2(0, -bottomAreaHeight), false);
        for (const auto& tName : tableNames) {
            // Apply search filter if set
            if (strlen(table_filter) > 0) {
                std::string lowerTName = tName;
                std::string lowerFilter = table_filter;
                for (auto& c : lowerTName) c = (char)std::tolower(c);
                for (auto& c : lowerFilter) c = (char)std::tolower(c);
                if (lowerTName.find(lowerFilter) == std::string::npos) continue;
            }

            size_t rowCount = 0;
            size_t colCount = 0;
            try {
                const Table& t = db.getTable(tName);
                rowCount = t.getRowCount();
                colCount = t.getColumns().size();
            } catch (...) {}

            std::string headerLabel = tName + " (" + std::to_string(rowCount) + " rows)";

            if (ImGui::CollapsingHeader(headerLabel.c_str())) {
                try {
                    Table& t = db.getTable(tName);

                    // Quick table actions: View in Active Tab or Open in New Tab
                    float availW = ImGui::GetContentRegionAvail().x;
                    float halfW = (availW - style.ItemSpacing.x) * 0.5f;
                    std::string quickSelectId = "View Top 50##" + tName;
                    if (ImGui::Button(quickSelectId.c_str(), ImVec2(halfW, 26))) {
                        if (QueryTab* tab = findTabById(activeTabId)) {
                            std::string q = "SELECT * FROM " + tName + " LIMIT 50;";
                            strncpy(tab->sqlInput, q.c_str(), sizeof(tab->sqlInput) - 1);
                            tab->sqlInput[sizeof(tab->sqlInput) - 1] = '\0';
                            runQueryInTab(*tab);
                            pendingSelectTabId = tab->id;
                        }
                    }
                    ImGui::SameLine();
                    std::string newTabSelectId = "+ New Tab##" + tName;
                    if (ImGui::Button(newTabSelectId.c_str(), ImVec2(-FLT_MIN, 26))) {
                        std::string q = "SELECT * FROM " + tName + " LIMIT 50;";
                        createNewTab(tName, q, true);
                    }

                    ImGui::Spacing();
                    for (const auto& col : t.getColumns()) {
                        ImGui::Bullet();
                        ImGui::Text("%s", col.getName().c_str());
                        ImGui::SameLine();

                        // Theme-aware colored type badge
                        std::string typeStr = col.getTypeString();
                        ImVec4 typeColor = tc.kwColor; // default INT
                        if (typeStr == "DOUBLE" || typeStr == "FLOAT") typeColor = tc.numColor;
                        else if (typeStr == "TEXT" || typeStr == "STRING" || typeStr == "VARCHAR") typeColor = tc.strColor;
                        else if (typeStr == "BOOL" || typeStr == "BOOLEAN") typeColor = tc.typeColor;

                        ImGui::TextColored(typeColor, "[%s]", typeStr.c_str());
                    }
                    ImGui::Spacing();
                } catch (...) {}
            }

            // Context menu on right click of table header
            if (ImGui::BeginPopupContextItem(tName.c_str())) {
                if (ImGui::MenuItem("Open in New Tab (Top 50)")) {
                    std::string q = "SELECT * FROM " + tName + " LIMIT 50;";
                    createNewTab(tName, q, true);
                }
                if (ImGui::MenuItem("SELECT * (Limit 50)")) {
                    if (QueryTab* tab = findTabById(activeTabId)) {
                        std::string q = "SELECT * FROM " + tName + " LIMIT 50;";
                        strncpy(tab->sqlInput, q.c_str(), sizeof(tab->sqlInput) - 1);
                        tab->sqlInput[sizeof(tab->sqlInput) - 1] = '\0';
                        runQueryInTab(*tab);
                        pendingSelectTabId = tab->id;
                    }
                }
                if (ImGui::MenuItem("SELECT COUNT(*)")) {
                    if (QueryTab* tab = findTabById(activeTabId)) {
                        std::string q = "SELECT COUNT(*) FROM " + tName + ";";
                        strncpy(tab->sqlInput, q.c_str(), sizeof(tab->sqlInput) - 1);
                        tab->sqlInput[sizeof(tab->sqlInput) - 1] = '\0';
                        runQueryInTab(*tab);
                        pendingSelectTabId = tab->id;
                    }
                }
                if (ImGui::MenuItem("DROP TABLE")) {
                    if (QueryTab* tab = findTabById(activeTabId)) {
                        std::string q = "DROP TABLE " + tName + ";";
                        strncpy(tab->sqlInput, q.c_str(), sizeof(tab->sqlInput) - 1);
                        tab->sqlInput[sizeof(tab->sqlInput) - 1] = '\0';
                        pendingSelectTabId = tab->id;
                    }
                }
                ImGui::EndPopup();
            }
        }
        ImGui::EndChild(); // TablesList

        // BOTTOM ACTION BUTTONS
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        if (!saveStatusMsg.empty()) {
            ImGui::TextColored(tc.statusOk, "%s", saveStatusMsg.c_str());
            ImGui::Spacing();
        }
        if (ImGui::Button("Save Database", ImVec2(-FLT_MIN, 28))) {
            try {
                db.saveToFile(DB_FILENAME);
                saveStatusMsg = "Saved successfully!";
            } catch (const std::exception& e) {
                saveStatusMsg = std::string("Save failed: ") + e.what();
            }
        }

        ImGui::Spacing();
        if (ImGui::Button("Exit Studio", ImVec2(-FLT_MIN, 28))) {
            glfwSetWindowShouldClose(window, true);
        }
        ImGui::Dummy(ImVec2(0, 8.0f));

        ImGui::EndChild(); // SchemaBrowser

        ImGui::End(); // MainLayout
        ImGui::PopStyleVar();

        // Render frame
        ImGui::Render();
        const ImVec4& bg = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
        glClearColor(bg.x, bg.y, bg.z, bg.w);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    // Cleanup before exiting
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();

    db.saveToFile(DB_FILENAME);
    return 0;
}