#include <algorithm>
#include <cctype>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

// DataVault: a small in-memory database with a command-line interface.

// A record is one row, e.g. {"name": "Asha", "age": "21"}. A table is a list of rows.
using Record = std::map<std::string, std::string>;
using Table = std::vector<Record>;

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

void printHelp() {
    std::cout << "Commands:\n"
              << "  INSERT key=value [key=value ...]   Add a record\n"
              << "  SELECT ALL                         Show every record\n"
              << "  HELP                               Show this list\n"
              << "  QUIT                               Exit the program\n";
}

// Handles: INSERT key=value [key=value ...]
// The record is saved only if every pair is valid.
void insertRecord(Table& table, const std::vector<std::string>& tokens) {
    if (tokens.size() < 2) {
        std::cout << "Error: INSERT needs at least one key=value pair.\n";
        return;
    }

    Record record;
    for (size_t i = 1; i < tokens.size(); i++) {
        size_t pos = tokens[i].find('=');
        if (pos == std::string::npos) {
            std::cout << "Error: '" << tokens[i] << "' is missing '='. Use key=value.\n";
            return;
        }

        std::string key = tokens[i].substr(0, pos);
        std::string value = tokens[i].substr(pos + 1);
        if (key.empty() || value.empty()) {
            std::cout << "Error: '" << tokens[i] << "' needs both a key and a value.\n";
            return;
        }
        if (record.count(key) > 0) {
            std::cout << "Error: '" << key << "' was given twice.\n";
            return;
        }
        record[key] = value;
    }

    table.push_back(record);
    std::cout << "1 record inserted.\n";
}

// Handles: SELECT ALL. Prints every record as an aligned table.
void selectAll(const Table& table) {
    if (table.empty()) {
        std::cout << "The table is empty.\n";
        return;
    }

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

int main() {
    Table table;
    std::cout << "Welcome to DataVault! Type HELP to see the commands.\n";

    std::string line;
    while (true) {
        std::cout << "datavault> ";
        if (!std::getline(std::cin, line)) break;

        std::vector<std::string> tokens = split(line);
        if (tokens.empty()) continue;

        std::string command = toUpper(tokens[0]);

        if (command == "INSERT") {
            insertRecord(table, tokens);
        } else if (command == "SELECT") {
            if (tokens.size() == 2 && toUpper(tokens[1]) == "ALL") {
                selectAll(table);
            } else {
                std::cout << "Error: did you mean SELECT ALL?\n";
            }
        } else if (command == "HELP") {
            printHelp();
        } else if (command == "QUIT") {
            std::cout << "Goodbye!\n";
            break;
        } else {
            std::cout << "Error: unknown command '" << tokens[0] << "'. Type HELP.\n";
        }
    }
    return 0;
}
