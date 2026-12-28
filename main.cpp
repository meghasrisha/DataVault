#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

// DataVault: a small database with a command-line interface.
// Records live in memory while it runs and are saved to a text file on QUIT.

// A record is one row, e.g. {"name": "Asha", "age": "21"}. A table is a list of rows.
using Record = std::map<std::string, std::string>;
using Table = std::vector<Record>;

const std::string SAVE_FILE = "datavault.txt";

enum class Action { Insert, SelectAll, SelectWhere, Update, Delete, Help, Quit, Invalid };

// What the user asked for, after parsing. The parser fills this in and
// runCommand() carries it out, so neither needs to know how the other works.
struct Command {
    Action action = Action::Invalid;
    Record where;       // conditions that a record must match
    Record values;      // fields to insert, or fields to change
    std::string error;  // what went wrong when action is Invalid
};

// Removes spaces from both ends of the text.
std::string trim(const std::string& text) {
    const std::string spaces = " \t\r\n";
    size_t start = text.find_first_not_of(spaces);
    if (start == std::string::npos) return "";
    size_t end = text.find_last_not_of(spaces);
    return text.substr(start, end - start + 1);
}

// Cuts a line into words, ignoring extra spaces.
std::vector<std::string> split(const std::string& line) {
    std::vector<std::string> tokens;
    std::istringstream ss(line);
    std::string token;
    while (std::getline(ss, token, ' ')) {
        token = trim(token);
        if (!token.empty()) tokens.push_back(token);
    }
    return tokens;
}

// Lets commands work in any letter case, e.g. insert or INSERT.
std::string toUpper(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return text;
}

// ---------- Parsing: text -> Command ----------

// Splits "key=value" and adds it to the record. Returns false and sets error if it is invalid.
bool addPair(const std::string& text, Record& record, std::string& error) {
    size_t pos = text.find('=');
    if (pos == std::string::npos) {
        error = "'" + text + "' is missing '='. Use key=value.";
        return false;
    }

    std::string key = text.substr(0, pos);
    std::string value = text.substr(pos + 1);
    if (key.empty() || value.empty()) {
        error = "'" + text + "' needs both a key and a value.";
        return false;
    }
    if (text.find(';') != std::string::npos) {
        error = "'" + text + "' contains ';', which the save file uses to separate fields.";
        return false;
    }
    if (record.count(key) > 0) {
        error = "'" + key + "' was given twice.";
        return false;
    }
    record[key] = value;
    return true;
}

// Reads every token from pos to the end as key=value pairs.
bool parsePairs(const std::vector<std::string>& tokens, size_t pos, Record& record, std::string& error) {
    for (; pos < tokens.size(); pos++) {
        if (!addPair(tokens[pos], record, error)) return false;
    }
    return true;
}

// Reads: WHERE field=value [AND field=value ...]
// Afterwards pos points at the first token that is not part of the condition.
bool parseWhere(const std::vector<std::string>& tokens, size_t& pos, Record& where, std::string& error) {
    if (pos >= tokens.size() || toUpper(tokens[pos]) != "WHERE") {
        error = toUpper(tokens[0]) + " needs WHERE field=value.";
        return false;
    }

    // Each turn starts on WHERE or AND, so the next token must be a condition
    while (pos < tokens.size() && (where.empty() || toUpper(tokens[pos]) == "AND")) {
        std::string keyword = toUpper(tokens[pos]);
        pos++;
        if (pos >= tokens.size()) {
            error = keyword + " needs a field=value condition after it.";
            return false;
        }
        if (!addPair(tokens[pos], where, error)) return false;
        pos++;
    }
    return true;
}

// Turns the words of one line into a Command. It never touches the table.
Command parseCommand(const std::vector<std::string>& tokens) {
    Command command;
    std::string name = toUpper(tokens[0]);
    size_t pos = 1;

    if (name == "INSERT") {
        if (tokens.size() < 2) {
            command.error = "INSERT needs at least one key=value pair.";
        } else if (parsePairs(tokens, pos, command.values, command.error)) {
            command.action = Action::Insert;
        }
    } else if (name == "SELECT") {
        if (tokens.size() == 2 && toUpper(tokens[1]) == "ALL") {
            command.action = Action::SelectAll;
        } else if (tokens.size() < 2 || toUpper(tokens[1]) != "WHERE") {
            command.error = "use SELECT ALL or SELECT WHERE field=value.";
        } else if (parseWhere(tokens, pos, command.where, command.error)) {
            if (pos == tokens.size()) {
                command.action = Action::SelectWhere;
            } else {
                command.error = "unexpected '" + tokens[pos] + "'. Join conditions with AND.";
            }
        }
    } else if (name == "UPDATE") {
        if (parseWhere(tokens, pos, command.where, command.error)) {
            if (pos >= tokens.size() || toUpper(tokens[pos]) != "SET") {
                command.error = "UPDATE needs SET field=value after the condition.";
            } else if (pos + 1 == tokens.size()) {
                command.error = "SET needs at least one field=value pair.";
            } else if (parsePairs(tokens, pos + 1, command.values, command.error)) {
                command.action = Action::Update;
            }
        }
    } else if (name == "DELETE") {
        if (parseWhere(tokens, pos, command.where, command.error)) {
            if (pos == tokens.size()) {
                command.action = Action::Delete;
            } else {
                command.error = "unexpected '" + tokens[pos] + "'. Join conditions with AND.";
            }
        }
    } else if (name == "HELP") {
        command.action = Action::Help;
    } else if (name == "QUIT") {
        command.action = Action::Quit;
    } else {
        command.error = "unknown command '" + tokens[0] + "'. Type HELP.";
    }
    return command;
}

// ---------- Execution: Command -> result ----------

void printHelp() {
    std::cout << "Commands:\n"
              << "  INSERT key=value [key=value ...]              Add a record\n"
              << "  SELECT ALL                                    Show every record\n"
              << "  SELECT WHERE field=value                      Show matching records\n"
              << "  UPDATE WHERE field=value SET field2=value2    Change matching records\n"
              << "  DELETE WHERE field=value                      Remove matching records\n"
              << "  HELP                                          Show this list\n"
              << "  QUIT                                          Save and exit\n"
              << "Add more conditions with AND, e.g. SELECT WHERE age=21 AND name=Asha\n";
}

// Prints records as an aligned table.
void printTable(const Table& table) {
    // Pass 1: find every column and its widest text
    std::map<std::string, size_t> widths;
    for (const Record& record : table) {
        for (const auto& [key, value] : record) {
            widths[key] = std::max({widths[key], key.size(), value.size()});
        }
    }

    // Pass 2: print the header, a divider, then the rows
    std::cout << std::left;
    for (const auto& [key, width] : widths) {
        std::cout << "| " << std::setw(width) << key << " ";
    }
    std::cout << "|\n";

    for (const auto& [key, width] : widths) {
        std::cout << "|" << std::string(width + 2, '-');
    }
    std::cout << "|\n";

    for (const Record& record : table) {
        for (const auto& [key, width] : widths) {
            auto found = record.find(key);
            std::string value = (found != record.end()) ? found->second : "";
            std::cout << "| " << std::setw(width) << value << " ";
        }
        std::cout << "|\n";
    }
    std::cout << table.size() << " record(s).\n";
}

// True if the record has every field in the condition with exactly that value.
bool matches(const Record& record, const Record& where) {
    for (const auto& [key, value] : where) {
        auto found = record.find(key);
        if (found == record.end() || found->second != value) return false;
    }
    return true;
}

void selectAll(const Table& table) {
    if (table.empty()) {
        std::cout << "The table is empty.\n";
        return;
    }
    printTable(table);
}

void selectWhere(const Table& table, const Record& where) {
    Table found;
    std::copy_if(table.begin(), table.end(), std::back_inserter(found),
                 [&](const Record& record) { return matches(record, where); });

    if (found.empty()) {
        std::cout << "No matching records.\n";
        return;
    }
    printTable(found);
}

void updateWhere(Table& table, const Record& where, const Record& values) {
    size_t count = 0;
    for (Record& record : table) {  // Record& so we change the real record, not a copy
        if (!matches(record, where)) continue;
        for (const auto& [key, value] : values) {
            record[key] = value;
        }
        count++;
    }
    std::cout << count << " record(s) updated.\n";
}

void deleteWhere(Table& table, const Record& where) {
    // Build a new table of the records to keep, which is safer than erasing while looping
    Table kept;
    for (const Record& record : table) {
        if (!matches(record, where)) kept.push_back(record);
    }
    std::cout << table.size() - kept.size() << " record(s) deleted.\n";
    table = kept;
}

// Carries out a command. QUIT is handled in main because it ends the loop.
void runCommand(const Command& command, Table& table) {
    switch (command.action) {
        case Action::Insert:
            table.push_back(command.values);
            std::cout << "1 record inserted.\n";
            break;
        case Action::SelectAll:
            selectAll(table);
            break;
        case Action::SelectWhere:
            selectWhere(table, command.where);
            break;
        case Action::Update:
            updateWhere(table, command.where, command.values);
            break;
        case Action::Delete:
            deleteWhere(table, command.where);
            break;
        case Action::Help:
            printHelp();
            break;
        case Action::Invalid:
            std::cout << "Error: " << command.error << "\n";
            break;
        case Action::Quit:
            break;
    }
}

// ---------- Saving and loading ----------

// Writes one record per line, e.g. age=21;name=Asha
bool saveTable(const std::string& path, const Table& table) {
    std::ofstream file(path);
    for (const Record& record : table) {
        std::string separator;
        for (const auto& [key, value] : record) {
            file << separator << key << "=" << value;
            separator = ";";
        }
        file << "\n";
    }
    file.close();

    if (!file) {
        std::cout << "Error: could not save to " << path << ".\n";
        return false;
    }
    std::cout << "Saved " << table.size() << " record(s) to " << path << ".\n";
    return true;
}

// Reads the save file into the table. A missing file is fine: it means a first run.
// Returns false if the file is unreadable, so that QUIT cannot overwrite it.
bool loadTable(const std::string& path, Table& table) {
    if (!std::filesystem::exists(path)) return true;

    std::ifstream file(path);
    if (!file) {
        std::cout << "Error: could not open " << path << ".\n";
        return false;
    }

    std::string line;
    size_t lineNumber = 0;
    while (std::getline(file, line)) {
        lineNumber++;
        line = trim(line);
        if (line.empty()) continue;

        Record record;
        std::istringstream fields(line);
        std::string field;
        std::string error;
        while (std::getline(fields, field, ';')) {
            if (!addPair(field, record, error)) {
                std::cout << "Error in " << path << ", line " << lineNumber << ": " << error << "\n";
                return false;
            }
        }
        table.push_back(record);
    }
    std::cout << "Loaded " << table.size() << " record(s) from " << path << ".\n";
    return true;
}

int main() {
    std::cout << "Welcome to DataVault! Type HELP to see the commands.\n";

    Table table;
    if (!loadTable(SAVE_FILE, table)) {
        std::cout << "Fix or move the file, then start again. Nothing was changed.\n";
        return 1;
    }

    std::string line;
    while (true) {
        std::cout << "datavault> ";
        if (!std::getline(std::cin, line)) break;

        std::vector<std::string> tokens = split(line);
        if (tokens.empty()) continue;

        Command command = parseCommand(tokens);
        if (command.action == Action::Quit) break;
        runCommand(command, table);
    }

    bool saved = saveTable(SAVE_FILE, table);
    std::cout << "Goodbye!\n";
    return saved ? 0 : 1;
}
