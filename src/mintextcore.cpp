#include <iostream>
#include <limits>
#include <vector>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <curses.h>
#include <fstream>
#include <map>
#include <regex>
#include "mintextlib.h"
#ifdef _WIN32
#include <windows.h>

BOOL WINAPI CtrlHandler(DWORD fdwCtrlType)
{
    switch (fdwCtrlType)
    {
    case CTRL_C_EVENT:
        return TRUE;
    default:
        return FALSE;
    }
}
void disable_quick_edit()
{
    HANDLE hInput = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    if (GetConsoleMode(hInput, &mode))
    {
        mode &= ~ENABLE_QUICK_EDIT_MODE;
        mode |= ENABLE_EXTENDED_FLAGS;
        SetConsoleMode(hInput, mode);
    }
}
#endif

// Global variables
std::vector<std::string> lines = {""};
int cursor_y = 0;
int cursor_x = 0;
std::string clipboard = "";
bool running = true;
std::string filename = "untitled.txt";
std::vector<TextAction> undo_stack;
std::vector<TextAction> redo_stack;
const size_t MAX_HISTORY = 1000;
int last_max_y = 0;
int last_max_x = 0;
int max_y, max_x;
int scroll_y = 0;
int scroll_x = 0;
int sel_anchor_y = -1, sel_anchor_x = -1;
bool is_selecting = false;
std::map<std::string, int> syntax_map;
SR *active_rule = nullptr;
std::vector<SR> special_rules;
std::string promptt = "> ";
int tabsize = 4;
bool identmode = true;
int dynamic_pair_count = 10;

// Main
void clear_screen()
{
    getmaxyx(stdscr, max_y, max_x);
    erase();
    refresh();
}

void set_raw_mode()
{
    initscr();
    start_color();
    raw();
    noecho();
    keypad(stdscr, TRUE);
    notimeout(stdscr, FALSE);
    mousemask(ALL_MOUSE_EVENTS | REPORT_MOUSE_POSITION, NULL);
    mouseinterval(0);
    init_pair(1, COLOR_RED, COLOR_BLACK);
    init_pair(2, COLOR_GREEN, COLOR_BLACK);
    init_pair(3, COLOR_YELLOW, COLOR_BLACK);
    init_pair(4, COLOR_CYAN, COLOR_BLACK);
    init_pair(5, COLOR_MAGENTA, COLOR_BLACK);
    init_pair(6, COLOR_BLUE, COLOR_BLACK);
    init_pair(7, COLOR_WHITE, COLOR_BLACK);

#ifdef _WIN32
    SetConsoleCtrlHandler(CtrlHandler, TRUE);
    disable_quick_edit();
#endif

    curs_set(1);
    getmaxyx(stdscr, last_max_y, last_max_x);
}
Range get_ordered_range()
{
    Range r = {sel_anchor_y, sel_anchor_x, cursor_y, cursor_x};
    if (r.start_y > r.end_y || (r.start_y == r.end_y && r.start_x > r.end_x))
    {
        std::swap(r.start_y, r.end_y);
        std::swap(r.start_x, r.end_x);
    }
    return r;
}

void unset_raw_mode()
{
    endwin();
}

void check_resize()
{
    int new_max_y, new_max_x;
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi))
    {
        new_max_x = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        new_max_y = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
    }
    else
    {
        return;
    }
#else
    resizeterm(new_y, new_x);
    render_editor();
#endif
    if (new_max_y != last_max_y || new_max_x != last_max_x)
    {
        resize_term(new_max_y, new_max_x);
        last_max_y = new_max_y;
        last_max_x = new_max_x;
        max_y = new_max_y;
        max_x = new_max_x;
        if (cursor_y >= new_max_y + scroll_y - 1)
        {
            scroll_y = std::max(0, cursor_y - new_max_y + 2);
        }
        clear();
    }
}

void load_syntax(const std::string &file_ext)
{
    syntax_map.clear();
    special_rules.clear();
    std::string syntax_path = "syntax/" + file_ext + ".syntax";
    std::ifstream file(syntax_path);
    if (!file.is_open())
        return;
    std::string line;
    while (std::getline(file, line))
    {
        if (line.empty())
            continue;

        bool is_ml = (line.find("--multi_line") != std::string::npos);
        bool is_cmt = (line.find("--comment") != std::string::npos);
        size_t open_brace = line.find('{');
        size_t close_brace = line.find('}');
        if (open_brace != std::string::npos && close_brace != std::string::npos)
        {
            std::string attr_name = line.substr(0, open_brace);
            int attr = A_NORMAL;
            if (attr_name.find("COLOR_RED") != std::string::npos)
                attr = COLOR_PAIR(1) | A_BOLD;
            else if (attr_name.find("COLOR_GREEN") != std::string::npos)
                attr = COLOR_PAIR(2);
            else if (attr_name.find("COLOR_YELLOW") != std::string::npos)
                attr = COLOR_PAIR(3) | A_BOLD;
            else if (attr_name.find("COLOR_CYAN") != std::string::npos)
                attr = COLOR_PAIR(4) | A_BOLD;
            else if (attr_name.find("COLOR_MAGENTA") != std::string::npos)
                attr = COLOR_PAIR(5) | A_BOLD;
            else if (attr_name.find("COLOR_BLUE") != std::string::npos)
                attr = COLOR_PAIR(6) | A_BOLD;
            else if (attr_name.find("COLOR_WHITE") != std::string::npos)
                attr = COLOR_PAIR(7);
            else if (attr_name.find("COLOR_ORANGE") != std::string::npos)
                attr = COLOR_PAIR(3);
            std::string content = line.substr(open_brace + 1, close_brace - open_brace - 1);

            if (is_ml)
            {
                std::string s_del, e_del;
                size_t s_pos = content.find("start:");
                size_t e_pos = content.find("end:");

                if (s_pos != std::string::npos && e_pos != std::string::npos)
                {
                    s_del = content.substr(s_pos + 6, e_pos - (s_pos + 6));
                    e_del = content.substr(e_pos + 4);
                }
                else
                {
                    std::stringstream ss(content);
                    ss >> s_del;
                    e_del = s_del;
                }
                auto trim = [](std::string &s)
                {
                    s.erase(0, s.find_first_not_of(" "));
                    s.erase(s.find_last_not_of(" ") + 1);
                };
                trim(s_del);
                trim(e_del);

                special_rules.push_back({s_del, e_del, attr, true, is_cmt});
            }
            else
            {
                std::stringstream ss(content);
                std::string word;
                while (ss >> word)
                {
                    syntax_map[word] = attr;
                }
            }
        }
    }
    special_rules.push_back({"\"", "\"", COLOR_PAIR(5), false, false});
    special_rules.push_back({"'", "'", COLOR_PAIR(5), false, false});
    special_rules.push_back({"//", "\n", COLOR_PAIR(2), false});
    special_rules.push_back({"#", "\n", COLOR_PAIR(2), false});
    special_rules.push_back({"--", "\n", COLOR_PAIR(2), false});
}

void rfind(const std::string &word)
{
    if (word.empty())
        return;
    for (int y = cursor_y; y < (int)lines.size(); ++y)
    {
        size_t start_x = (y == cursor_y) ? cursor_x + 1 : 0;
        size_t found = lines[y].find(word, start_x);

        if (found != std::string::npos)
        {
            cursor_y = y;
            cursor_x = (int)found;
            render_editor();
            return;
        }
    }
    for (int y = 0; y <= cursor_y; ++y)
    {
        size_t found = lines[y].find(word);
        if (found != std::string::npos)
        {
            cursor_y = y;
            cursor_x = (int)found;
            render_editor();
            return;
        }
    }
}

void rreplace(const std::string &current_word, const std::string &new_word)
{
    if (current_word.empty())
        return;
    bool changed = false;
    record_action(ActionType::INSERT_TEXT, cursor_y, cursor_x, "");
    for (int y = 0; y < (int)lines.size(); ++y)
    {
        size_t pos = 0;
        while ((pos = lines[y].find(current_word, pos)) != std::string::npos)
        {
            lines[y].replace(pos, current_word.length(), new_word);
            pos += new_word.length();
            changed = true;
        }
    }

    if (changed)
    {
        render_editor();
    }
}

void statusbar()
{
    int max_y, max_x;
    getmaxyx(stdscr, max_y, max_x);
    attron(A_REVERSE);
    move(max_y - 1, 0);
    printw("'");
    printw(filename.c_str());
    printw("' X: '%d' Y: '%d' Ln: '%zu' Selection: '%d'", cursor_x, cursor_y, lines.size(), is_selecting);

    for (int i = 0; i < max_x - (filename.length() + 18); ++i)
    {
        printw(" ");
        getmaxyx(stdscr, max_y, max_x);
    }
    attroff(A_REVERSE);
    refresh();
}

void cmdbar()
{
    int max_y, max_x;
    getmaxyx(stdscr, max_y, max_x);
    move(max_y - 1, 0);
    clrtoeol();
    printw("%s", promptt.c_str());
    echo();
    curs_set(1);
    char buffer[256];
    getnstr(buffer, sizeof(buffer) - 1);
    noecho();
    std::string full_input(buffer);
    if (full_input.empty())
        return;
    std::vector<std::string> cmd_argv;
    std::stringstream ss(full_input);
    std::string temp;
    while (ss >> temp)
    {
        cmd_argv.push_back(temp);
    }

    if (cmd_argv.empty())
        return;

    std::string cmd = cmd_argv[0];

    if (cmd == "quit" || cmd == "q")
    {
        running = false;
    }
    else if (cmd == "save" || cmd == "sv")
    {
        if (cmd_argv.size() > 1)
        {
            changefilename(cmd_argv[1]);
            overwrite_file();
        }
        else
        {
            overwrite_file();
        }
    }
    else if (cmd == "load" || cmd == "ld")
    {
        if (cmd_argv.size() > 1)
        {
            load_file(cmd_argv[1]);
        }
    }
    else if (cmd == "name")
    {
        if (cmd_argv.size() > 1)
        {
            std::string new_name = cmd_argv[1];
            changefilename(new_name);
            size_t dot_pos = new_name.find_last_of('.');
            if (dot_pos != std::string::npos)
            {
                load_syntax(new_name.substr(dot_pos + 1));
            }
        }
    }
    else if (cmd == "overwrite" || cmd == "ow" || cmd == "w")
    {
        overwrite_file();
    }
    else if (cmd == "end" || cmd == "e")
    {
        cursor_y = (lines.empty()) ? 0 : (int)lines.size() - 1;
        cursor_x = (lines.empty()) ? 0 : (int)lines[cursor_y].length();
    }
    else if (cmd == "gotoy" || cmd == "y" || cmd == "line")
    {
        if (cmd_argv.size() > 1)
        {
            try
            {
                int target_y = std::stoi(cmd_argv[1]) - 1;
                cursor_y = std::max(0, std::min(target_y, (int)lines.size() - 1));
                cursor_x = std::min(cursor_x, (int)lines[cursor_y].length());
            }
            catch (...)
            {
            }
        }
    }
    else if (cmd == "gotox" || cmd == "x")
    {
        if (cmd_argv.size() > 1)
        {
            try
            {
                int target_x = std::stoi(cmd_argv[1]);
                cursor_x = std::max(0, std::min(target_x, (int)lines[cursor_y].length()));
            }
            catch (...)
            {
            }
        }
    }
    else if (cmd == "find" || cmd == "grep" || cmd == "f")
    {
        rfind(cmd_argv[1]);
    }
    else if (cmd == "replace" || cmd == "rep" || cmd == "r")
    {
        rreplace(cmd_argv[1], cmd_argv[2]);
    }
    else if (cmd == "prompt" || cmd == "p")
    {
        promptt = cmd_argv[1];
    }
    else if (cmd == "tabsize" || cmd == "tab" || cmd == "t")
    {
        tabsize = std::stoi(cmd_argv[1]);
    }
    else if (cmd == "setident" || cmd == "si")
    {
        if (!identmode)
        {
            identmode = true;
        }
        else
        {
            identmode = false;
        }
    }
    render_editor();
}

void set_window_name(const std::string &new_title)
{
    std::cout << "\033]0;" << new_title << "\007" << std::flush;
}

std::string get_key()
{
    int key = getch();

    if (key == KEY_UP)
        return "UP";
    else if (key == KEY_DOWN)
        return "DOWN";
    else if (key == KEY_LEFT)
        return "LEFT";
    else if (key == KEY_RIGHT)
        return "RIGHT";
    else if (key == KEY_DC)
        return "DEL";
    else if (key == KEY_NPAGE)
        return "PGDN";
    else if (key == 5)
        return "CTRL_E";
    else if (key == KEY_END)
        return "END";
    else if (key == KEY_RESIZE)
        return "RESIZE";
    else if (key == 3)
        return "CTRL_C";
    else if (key == 22)
        return "CTRL_V";
    else if (key == 17)
        return "CTRL_Q";
    else if (key == 8 || key == 127 || key == KEY_BACKSPACE)
        return "BACKSPACE";
    else if (key == 10 || key == 13 || key == KEY_ENTER)
        return "ENTER";
    else if (key == 19)
        return "CTRL_S";
    else if (key == 26)
        return "CTRL_Z";
    else if (key == 25)
        return "CTRL_Y";
    else if (key == 15)
        return "CTRL_O";
    else if (key == 1)
        return "CTRL_A";
    else if (key == 24)
        return "CTRL_X";
    else if (key == KEY_MOUSE)
        return "MOUSE";
    else if (key == '\t')
        return "TAB";

    else if (key >= 32 && key <= 126)
        return std::string(1, static_cast<char>(key));

    return "UNKNOWN";
}

std::string getleadingwhitespace(const std::string &line)
{
    if (identmode)
    {
        size_t first_non_space = line.find_first_not_of(" \t");
        if (first_non_space == std::string::npos)
        {
            return "";
        }
        return line.substr(0, first_non_space);
    }
    else
    {
        return "";
    }
}

void render_editor()
{
    check_resize();
    erase();
    const int LINE_NUM_WIDTH = 5;
    const int EDIT_HEIGHT = max_y - 1;

    if (cursor_y < scroll_y)
        scroll_y = cursor_y;
    if (cursor_y >= scroll_y + EDIT_HEIGHT)
        scroll_y = cursor_y - EDIT_HEIGHT + 1;
    if (cursor_x < scroll_x)
        scroll_x = cursor_x;
    if (cursor_x >= scroll_x + (max_x - LINE_NUM_WIDTH))
        scroll_x = cursor_x - (max_x - LINE_NUM_WIDTH) + 1;

    Range r = get_ordered_range();

    int global_attr = -1;
    std::string active_closer = "";
    SR *current_active_rule = nullptr;
    for (int i = 0; i < EDIT_HEIGHT; ++i)
    {
        int line_index = scroll_y + i;

        if (line_index >= (int)lines.size())
        {
            attron(COLOR_PAIR(3));
            mvprintw(i, 0, ".");
            attroff(COLOR_PAIR(3));
            continue;
        }

        const std::string &line = lines[line_index];
        attron(COLOR_PAIR(3));
        mvprintw(i, 0, "%4d ", line_index + 1);
        attroff(COLOR_PAIR(3));

        for (int x = 0; x < (int)line.length(); ++x)
        {
            int disp_x = x - scroll_x;
            if (current_active_rule)
            {
                if (line.substr(x, current_active_rule->end.length()) == current_active_rule->end)
                {
                    attron(current_active_rule->attr);
                    if (disp_x >= 0 && disp_x < max_x - LINE_NUM_WIDTH)
                        mvaddch(i, disp_x + LINE_NUM_WIDTH, line[x]);
                    attroff(current_active_rule->attr);
                    if (current_active_rule->end.length() > 1)
                        x += current_active_rule->end.length() - 1;
                    current_active_rule = nullptr;
                    continue;
                }
                attron(current_active_rule->attr);
                if (disp_x >= 0 && disp_x < max_x - LINE_NUM_WIDTH)
                    mvaddch(i, disp_x + LINE_NUM_WIDTH, line[x]);
                attroff(current_active_rule->attr);
                continue;
            }
            bool rule_found = false;
            for (auto &rule : special_rules)
            {
                if (line.substr(x, rule.start.length()) == rule.start)
                {
                    if (rule.end == "\n")
                    {
                        attron(rule.attr);
                        for (int rem = x; rem < (int)line.length(); ++rem)
                        {
                            int r_disp = rem - scroll_x;
                            if (r_disp >= 0 && r_disp < max_x - LINE_NUM_WIDTH)
                                mvaddch(i, r_disp + LINE_NUM_WIDTH, line[rem]);
                        }
                        attroff(rule.attr);
                        x = line.length();
                        rule_found = true;
                        break;
                    }
                    if (rule.multi_line || rule.end != "\n")
                    {
                        current_active_rule = &rule;
                    }

                    attron(rule.attr);
                    if (disp_x >= 0 && disp_x < max_x - LINE_NUM_WIDTH)
                        mvaddch(i, disp_x + LINE_NUM_WIDTH, line[x]);
                    attroff(rule.attr);

                    if (rule.start.length() > 1)
                        x += rule.start.length() - 1;
                    rule_found = true;
                    break;
                }
            }
            if (rule_found)
                continue;
            if (!active_closer.empty())
            {
                if (line.substr(x, active_closer.length()) == active_closer)
                {
                    if (disp_x >= 0 && disp_x < max_x - LINE_NUM_WIDTH)
                    {
                        attron(global_attr);
                        for (int k = 0; k < (int)active_closer.length(); ++k)
                        {
                            if (disp_x + k < max_x - LINE_NUM_WIDTH)
                                mvaddch(i, disp_x + k + LINE_NUM_WIDTH, line[x + k]);
                        }
                        attroff(global_attr);
                    }
                    x += active_closer.length() - 1;
                    active_closer = "";
                    global_attr = -1;
                    continue;
                }
            }
            else
            {
                for (const auto &rule : special_rules)
                {
                    if (line.substr(x, rule.start.length()) == rule.start)
                    {
                        global_attr = rule.attr;
                        active_closer = rule.end;

                        if (active_closer == "\n")
                        {
                            attron(global_attr);
                            for (int rem = x; rem < (int)line.length(); ++rem)
                            {
                                int r_disp = rem - scroll_x;
                                if (r_disp >= 0 && r_disp < max_x - LINE_NUM_WIDTH)
                                    mvaddch(i, r_disp + LINE_NUM_WIDTH, line[rem]);
                            }
                            attroff(global_attr);
                            x = line.length();
                            global_attr = -1;
                            active_closer = "";
                        }
                        else
                        {
                            int disp_x = x - scroll_x;
                            if (disp_x >= 0 && disp_x < max_x - LINE_NUM_WIDTH)
                            {
                                attron(global_attr);
                                for (int k = 0; k < (int)rule.start.length(); ++k)
                                {
                                    if (disp_x + k < max_x - LINE_NUM_WIDTH)
                                        mvaddch(i, disp_x + k + LINE_NUM_WIDTH, line[x + k]);
                                }
                                attroff(global_attr);
                            }
                            x += rule.start.length() - 1;
                        }
                        goto next_char;
                    }
                }
            }
            if (disp_x >= 0 && disp_x < max_x - LINE_NUM_WIDTH)
            {
                bool in_selection = false;
                if (is_selecting)
                {
                    if (line_index > r.start_y && line_index < r.end_y)
                        in_selection = true;
                    else if (r.start_y == r.end_y && line_index == r.start_y)
                        in_selection = (x >= r.start_x && x < r.end_x);
                    else if (line_index == r.start_y)
                        in_selection = (x >= r.start_x);
                    else if (line_index == r.end_y)
                        in_selection = (x < r.end_x);
                }

                if (in_selection)
                    attron(A_REVERSE);

                if (global_attr != -1)
                {
                    attron(global_attr);
                    mvaddch(i, disp_x + LINE_NUM_WIDTH, line[x]);
                    attroff(global_attr);
                }
                else
                {
                    std::string word;
                    if (x == 0 || (!isalnum(line[x - 1]) && line[x - 1] != '_'))
                    {
                        int temp_x = x;
                        while (temp_x < (int)line.length() && (isalnum(line[temp_x]) || line[temp_x] == '_'))
                        {
                            word += line[temp_x++];
                        }
                        if (!word.empty() && syntax_map.count(word))
                        {
                            attron(syntax_map[word]);
                            for (int k = 0; k < (int)word.length(); ++k)
                            {
                                int kw_disp = disp_x + k;
                                if (kw_disp >= 0 && kw_disp < max_x - LINE_NUM_WIDTH)
                                    mvaddch(i, kw_disp + LINE_NUM_WIDTH, line[x + k]);
                            }
                            attroff(syntax_map[word]);
                            x += word.length() - 1;
                        }
                        else
                        {
                            mvaddch(i, disp_x + LINE_NUM_WIDTH, line[x]);
                        }
                    }
                    else
                    {
                        mvaddch(i, disp_x + LINE_NUM_WIDTH, line[x]);
                    }
                }
                if (in_selection)
                    attroff(A_REVERSE);
            }
        next_char:;
        }
        if (active_rule && !active_rule->multi_line)
        {
            active_rule = nullptr;
        }
        active_closer = "";
        global_attr = -1;
        if (active_closer == "\n")
        {
            active_closer = "";
            global_attr = -1;
        }
    }

    statusbar();
    move(cursor_y - scroll_y, cursor_x - scroll_x + LINE_NUM_WIDTH);
    refresh();
}

void record_action(ActionType type, int y, int x, const std::string &content)
{
    redo_stack.clear();
    undo_stack.push_back({type, y, x, content, cursor_x, cursor_y});
    if (undo_stack.size() > MAX_HISTORY)
    {
        undo_stack.erase(undo_stack.begin());
    }
}

void apply_action(const TextAction &action, bool undoing)
{
    ActionType type = action.type;

    // Reverse the action type if undoing
    if (undoing)
    {
        if (type == ActionType::INSERT_TEXT)
            type = ActionType::DELETE_TEXT;
        else if (type == ActionType::DELETE_TEXT)
            type = ActionType::INSERT_TEXT;
        else if (type == ActionType::SPLIT_LINE)
            type = ActionType::MERGE_LINE;
        else if (type == ActionType::MERGE_LINE)
            type = ActionType::SPLIT_LINE;
    }

    switch (type)
    {
    case ActionType::INSERT_TEXT:
        lines[action.y].insert(action.x, action.content);
        cursor_y = action.y;
        cursor_x = action.x + action.content.length();
        break;
    case ActionType::DELETE_TEXT:
        lines[action.y].erase(action.x, action.content.length());
        cursor_y = action.y;
        cursor_x = action.x;
        break;
    case ActionType::SPLIT_LINE:
    {
        std::string remaining = lines[action.y].substr(action.x);
        lines[action.y].erase(action.x);
        lines.insert(lines.begin() + action.y + 1, remaining);
        cursor_y = action.y + 1;
        cursor_x = 0;
        break;
    }
    case ActionType::MERGE_LINE:
    {
        std::string next_line = lines[action.y + 1];
        int old_len = lines[action.y].length();
        lines[action.y] += next_line;
        lines.erase(lines.begin() + action.y + 1);
        cursor_y = action.y;
        cursor_x = old_len;
        break;
    }
    }
}

void undo()
{
    if (undo_stack.empty())
        return;
    TextAction action = undo_stack.back();
    undo_stack.pop_back();
    apply_action(action, true);
    redo_stack.push_back(action);
}

void redo()
{
    if (redo_stack.empty())
        return;
    TextAction action = redo_stack.back();
    redo_stack.pop_back();
    apply_action(action, false);
    undo_stack.push_back(action);
}

void save_file()
{
    unset_raw_mode();

    std::cout << "\033[H";
    std::cout << "Save: " << std::flush;

    std::string new_filename_input;
    std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    std::getline(std::cin, new_filename_input);

    if (!new_filename_input.empty())
    {
        filename = new_filename_input;
    }

    FILE *file = fopen(filename.c_str(), "w");
    if (file)
    {
        for (const auto &line : lines)
        {
            fprintf(file, "%s\n", line.c_str());
        }
        fclose(file);
        std::cout << "\nFile '" << filename << "'Created";
    }
    else
    {
        std::cout << "\n\033[31mError\033[0m";
    }
    std::cout.flush();
    get_key();
    set_raw_mode();
    clear_screen();
    render_editor();
}

void changefilename(const std::string &new_name)
{
    if (!new_name.empty())
    {
        filename = new_name;
        set_window_name(filename);
    }
}

bool createfile()
{
    FILE *file = fopen(filename.c_str(), "w");
    if (file)
    {
        fclose(file);
        lines.clear();
        lines.emplace_back("");
        cursor_y = 0;
        cursor_x = 0;
        return true;
    }
    else
    {
        return false;
    }
}

void load_file(const std::string &file_to_load)
{
    if (!file_to_load.empty())
    {
        filename = file_to_load;
    }
    else
    {
        attroff(A_REVERSE);
        unset_raw_mode();
        std::cout << "\033[H";
        std::cout << "\033[0mEnter Path to load: " << std::flush;
        std::string load_filename_input;
        std::getline(std::cin, load_filename_input);

        if (!load_filename_input.empty())
        {
            filename = load_filename_input;
        }
    }

    FILE *file = fopen(filename.c_str(), "r");
    if (file)
    {
        std::vector<std::string> new_lines;
        char buffer[1024];
        while (fgets(buffer, sizeof(buffer), file))
        {
            std::string line(buffer);
            if (!line.empty() && line.back() == '\n')
                line.pop_back();
            new_lines.push_back(line);
        }
        fclose(file);
        if (new_lines.empty())
            new_lines.push_back("");
        lines = new_lines;
        cursor_y = 0;
        cursor_x = 0;
        size_t dot_pos = filename.find_last_of('.');
        if (dot_pos != std::string::npos)
        {
            std::string file_ext = filename.substr(dot_pos + 1);
            load_syntax(file_ext);
        }
    }
    else
    {
        std::cout << "\n\033[31mUnknown File path\033[0m\n";
    }
    std::cout.flush();
    get_key();
    set_raw_mode();
    clear_screen();
    set_window_name(filename);
    render_editor();
}

void overwrite_file()
{
    if (filename == "untitled.txt")
    {
        save_file();
        return;
    }
    if (lines.empty())
        return;
    FILE *file = fopen(filename.c_str(), "w");
    if (file)
    {
        for (size_t i = 0; i < lines.size(); ++i)
        {
            fputs(lines[i].c_str(), file);
            if (i < lines.size() - 1)
                fputc('\n', file);
        }
        fclose(file);
        int max_y, max_x;
        getmaxyx(stdscr, max_y, max_x);
        mvprintw(max_y - 1, 0, "SAVED: %s", filename.c_str());
        clrtoeol();
        refresh();
    }
    else
    {
        int max_y, max_x;
        getmaxyx(stdscr, max_y, max_x);
        mvprintw(max_y - 1, 0, "ERROR SAVING: %s", filename.c_str());
        clrtoeol();
        refresh();
    }
}

void delete_selection()
{
    Range r = get_ordered_range();
    if (r.start_y == r.end_y)
    {
        lines[r.start_y].erase(r.start_x, r.end_x - r.start_x);
    }
    else
    {
        std::string suffix = lines[r.end_y].substr(r.end_x);
        lines[r.start_y].erase(r.start_x);
        lines[r.start_y] += suffix;
        lines.erase(lines.begin() + r.start_y + 1, lines.begin() + r.end_y + 1);
    }
    cursor_y = r.start_y;
    cursor_x = r.start_x;
}

void handle_key(const std::string &key)
{
    if (key == "CTRL_Q")
        running = false;
    else if (key == "CTRL_Z")
        undo();
    else if (key == "CTRL_Y")
        redo();
    else if (key == "UP")
    {
        if (cursor_y > 0)
            cursor_y--;
        cursor_x = std::min(cursor_x, (int)lines[cursor_y].length());
    }
    else if (key == "DOWN")
    {
        if (cursor_y < lines.size() - 1)
            cursor_y++;
        cursor_x = std::min(cursor_x, (int)lines[cursor_y].length());
    }
    else if (key == "LEFT")
    {
        if (cursor_x > 0)
            cursor_x--;
    }
    else if (key == "RIGHT")
    {
        if (cursor_x < lines[cursor_y].length())
            cursor_x++;
    }
    else if (key == "ENTER")
    {
        record_action(ActionType::SPLIT_LINE, cursor_y, cursor_x, "");
        std::string remaining = lines[cursor_y].substr(cursor_x);
        lines[cursor_y].erase(cursor_x);
        lines.insert(lines.begin() + cursor_y + 1, remaining);
        cursor_y++;
        cursor_x = 0;
    }
    else if (key == "BACKSPACE")
    {
        if (is_selecting)
        {
            delete_selection();
            is_selecting = false;
        }
        else if (cursor_x > 0)
        {
            record_action(ActionType::DELETE_TEXT, cursor_y, cursor_x - 1, lines[cursor_y].substr(cursor_x - 1, 1));
            lines[cursor_y].erase(cursor_x - 1, 1);
            cursor_x--;
        }
        else if (cursor_y > 0)
        {
            record_action(ActionType::MERGE_LINE, cursor_y - 1, (int)lines[cursor_y - 1].length(), "");
            int old_len = lines[cursor_y - 1].length();
            lines[cursor_y - 1] += lines[cursor_y];
            lines.erase(lines.begin() + cursor_y);
            cursor_y--;
            cursor_x = old_len;
        }
    }
    else if (key == "DEL")
    {
        if (cursor_x < (int)lines[cursor_y].length()) 
        {
            lines[cursor_y].erase(cursor_x, 1);
        }
        else if (cursor_y < (int)lines.size() - 1)
        {
            record_action(ActionType::MERGE_LINE, cursor_y, cursor_x, "");
            std::string next_line = lines[cursor_y + 1];
            lines[cursor_y] += next_line;
            lines.erase(lines.begin() + cursor_y + 1);
        }
    }
    else if (key == "PGDN")
    {
        lines.insert(lines.begin() + cursor_y + 1, "");
        cursor_y++;
        cursor_x = 0;
    }
    else if (key == "CTRL_C")
    {
        if (is_selecting)
        {
            Range r = get_ordered_range();
            clipboard = "";
            for (int i = r.start_y; i <= r.end_y; ++i)
            {
                int x1 = (i == r.start_y) ? r.start_x : 0;
                int x2 = (i == r.end_y) ? r.end_x : lines[i].length();
                clipboard += lines[i].substr(x1, x2 - x1);
                if (i < r.end_y)
                    clipboard += "\n";
            }
            is_selecting = false;
        }
        else
        {
            clipboard = lines[cursor_y];
        }
    }
    else if (key == "CTRL_V")
    {
        if (clipboard.empty())
            return;

        size_t newline_pos = clipboard.find('\n');
        if (newline_pos == std::string::npos)
        {
            // Single-line paste
            record_action(ActionType::INSERT_TEXT, cursor_y, cursor_x, clipboard);
            lines[cursor_y].insert(cursor_x, clipboard);
            cursor_x += clipboard.length();
        }
        else
        {
            // Multi-line paste
            std::string original_suffix = lines[cursor_y].substr(cursor_x);
            lines[cursor_y].erase(cursor_x);

            std::vector<std::string> pasted_lines;
            size_t start = 0;
            size_t end = clipboard.find('\n');
            while (end != std::string::npos)
            {
                pasted_lines.push_back(clipboard.substr(start, end - start));
                start = end + 1;
                end = clipboard.find('\n', start);
            }
            pasted_lines.push_back(clipboard.substr(start));

            if (pasted_lines.empty())
                return;

            // First segment appends to current line
            lines[cursor_y] += pasted_lines[0];

            if (pasted_lines.size() == 1)
            {
                lines[cursor_y] += original_suffix;
                cursor_x += pasted_lines[0].length();
            }
            else
            {
                // Insert intermediate and final lines
                int target_y = cursor_y + pasted_lines.size() - 1;
                for (size_t i = 1; i < pasted_lines.size() - 1; ++i)
                {
                    lines.insert(lines.begin() + cursor_y + i, pasted_lines[i]);
                }
                std::string last_line = pasted_lines.back() + original_suffix;
                lines.insert(lines.begin() + target_y, last_line);
                
                cursor_y = target_y;
                cursor_x = pasted_lines.back().length();
            }
        }
    }
    else if (key == "CTRL_E")
    {
        save_file();
        running = false;
    }
    else if (key == "TAB")
    {
        lines[cursor_y].insert(cursor_x, std::string(tabsize, ' '));
        cursor_x += tabsize;
    }
    else if (key == "CTRL_Q")
    {
        running = false;
    }
    else if (key == "CTRL_S")
    {
        load_file("");
    }
    else if (key == "CTRL_Z")
    {
        undo();
    }
    else if (key == "CTRL_Y")
    {
        redo();
    }
    else if (key == "CTRL_O")
    {
        overwrite_file();
    }
    else if (key == "CTRL_A")
    {
        is_selecting = !is_selecting;
        if (is_selecting)
        {
            sel_anchor_y = cursor_y;
            sel_anchor_x = cursor_x;
        }
        else
        {
            sel_anchor_y = -1;
            sel_anchor_x = -1;
        }
    }
    else if (key == "CTRL_X")
    {
        cmdbar();
    }
    else if (key == "MOUSE")
    {
        MEVENT event;
        if (nc_getmouse(&event) == OK)
        {
            int clicked_y = event.y + scroll_y;
            int clicked_x = event.x - 5 + scroll_x;
            if (event.bstate & BUTTON4_PRESSED)
            {
                if (scroll_y > 0)
                    scroll_y--;
            }
            else if (event.bstate & BUTTON5_PRESSED)
            {
                scroll_y++;
            }
            else if (event.bstate & BUTTON1_PRESSED)
            {
                is_selecting = true;
                cursor_y = std::max(0, std::min(clicked_y, (int)lines.size() - 1));
                cursor_x = std::max(0, std::min(clicked_x, (int)lines[cursor_y].length()));
                sel_anchor_y = cursor_y;
                sel_anchor_x = cursor_x;
            }
            else if (event.bstate & (BUTTON1_PRESSED | REPORT_MOUSE_POSITION))
            {
                if (is_selecting)
                {
                    cursor_y = std::max(0, std::min(clicked_y, (int)lines.size() - 1));
                    cursor_x = std::max(0, std::min(clicked_x, (int)lines[cursor_y].length()));
                }
            }
            else if (event.bstate & BUTTON1_RELEASED)
            {
                if (cursor_y == sel_anchor_y && cursor_x == sel_anchor_x)
                {
                    is_selecting = false;
                }
            }
        }
    }
    else if (key.length() == 1)
    {
        record_action(ActionType::INSERT_TEXT, cursor_y, cursor_x, key);
        lines[cursor_y].insert(cursor_x, key);
        cursor_x++;
    }

    if (!lines.empty())
    {
        cursor_y = std::max(0, std::min(cursor_y, (int)lines.size() - 1));
        cursor_x = std::min(cursor_x, (int)lines[cursor_y].length());
    }
}