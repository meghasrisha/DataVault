#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

// DataVault: a small database with a command-line interface.
// Records live in memory while it runs and are saved to a text file on QUIT.

// A record is one row, e.g. {"name": "Asha", "age": "21"}. A table is a list of rows.
using Record = std::map<std::string, std::string>;
using Table = std::vector<Record>;

// An index maps each value of one field to the positions of the records that have it,
// e.g. for name: {"Asha": [0, 4], "Ravi": [1]}. Positions are kept in ascending order.
using FieldIndex = std::unordered_map<std::string, std::vector<size_t>>;

// The records plus every index on them, keyed by field name.
struct Database {
    Table table;
    std::map<std::string, FieldIndex> indexes;
};

const std::string SAVE_FILE = "datavault.txt";
const std::string DEFAULT_INDEX = "name";

enum class Action { Insert, SelectAll, SelectWhere, Update, Delete, Index, Benchmark, Help, Quit, Invalid };

// What the user asked for, after parsing. The parser fills this in and
// runCommand() carries it out, so neither needs to know how the other works.
struct Command {
    Action action = Action::Invalid;
    Record where;       // conditions that a record must match
    Record values;      // fields to insert, or fields to change
    std::string field;  // field to index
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
    } else if (name == "INDEX") {
        if (tokens.size() != 2 || tokens[1].find_first_of("=;") != std::string::npos) {
            command.error = "INDEX needs one field name, e.g. INDEX age.";
        } else {
            command.field = tokens[1];
            command.action = Action::Index;
        }
    } else if (name == "BENCHMARK") {
        command.action = Action::Benchmark;
    } else if (name == "HELP") {
        command.action = Action::Help;
    } else if (name == "QUIT") {
        command.action = Action::Quit;
    } else {
        command.error = "unknown command '" + tokens[0] + "'. Type HELP.";
    }
    return command;
}

// ---------- Indexing and lookup ----------

FieldIndex buildIndex(const Table& table, const std::string& field) {
    FieldIndex index;
    for (size_t pos = 0; pos < table.size(); pos++) {
        auto found = table[pos].find(field);
        if (found != table[pos].end()) index[found->second].push_back(pos);
    }
    return index;
}

void addToIndex(FieldIndex& index, const std::string& value, size_t pos) {
    std::vector<size_t>& positions = index[value];
    positions.insert(std::lower_bound(positions.begin(), positions.end(), pos), pos);
}

void removeFromIndex(FieldIndex& index, const std::string& value, size_t pos) {
    std::vector<size_t>& positions = index[value];
    positions.erase(std::lower_bound(positions.begin(), positions.end(), pos));
    if (positions.empty()) index.erase(value);
}

// True if the record has every field in the condition with exactly that value.
bool matches(const Record& record, const Record& where) {
    for (const auto& [key, value] : where) {
        auto found = record.find(key);
        if (found == record.end() || found->second != value) return false;
    }
    return true;
}

// Slow path: checks every record.
std::vector<size_t> scanTable(const Table& table, const Record& where) {
    std::vector<size_t> found;
    for (size_t pos = 0; pos < table.size(); pos++) {
        if (matches(table[pos], where)) found.push_back(pos);
    }
    return found;
}

// Returns the positions of the matching records. If a field in the condition has an
// index, only the records it lists are checked. usedIndex is set to that field, or to
// "" after a full scan.
std::vector<size_t> findRecords(const Database& db, const Record& where, std::string& usedIndex) {
    usedIndex = "";
    const std::vector<size_t>* candidates = nullptr;
    for (const auto& [field, value] : where) {
        auto index = db.indexes.find(field);
        if (index == db.indexes.end()) continue;

        auto entry = index->second.find(value);
        if (entry == index->second.end()) {  // the index knows that no record has this value
            usedIndex = field;
            return {};
        }
        // With several indexes to choose from, the shortest list means the least work
        if (candidates == nullptr || entry->second.size() < candidates->size()) {
            candidates = &entry->second;
            usedIndex = field;
        }
    }
    if (candidates == nullptr) return scanTable(db.table, where);

    std::vector<size_t> found;
    for (size_t pos : *candidates) {
        if (matches(db.table[pos], where)) found.push_back(pos);
    }
    return found;
}

// ---------- Execution: Command -> result ----------

void printHelp() {
    std::cout << "Commands:\n"
              << "  INSERT key=value [key=value ...]              Add a record\n"
              << "  SELECT ALL                                    Show every record\n"
              << "  SELECT WHERE field=value                      Show matching records\n"
              << "  UPDATE WHERE field=value SET field2=value2    Change matching records\n"
              << "  DELETE WHERE field=value                      Remove matching records\n"
              << "  INDEX field                                   Make lookups on a field fast\n"
              << "  BENCHMARK                                     Time indexed and full-scan lookups\n"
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

void selectAll(const Table& table) {
    if (table.empty()) {
        std::cout << "The table is empty.\n";
        return;
    }
    printTable(table);
}

void insertRecord(Database& db, const Record& record) {
    size_t pos = db.table.size();
    db.table.push_back(record);
    for (auto& [field, index] : db.indexes) {
        auto found = record.find(field);
        if (found != record.end()) addToIndex(index, found->second, pos);
    }
}

void selectWhere(const Database& db, const Record& where) {
    std::string usedIndex;
    Table found;
    for (size_t pos : findRecords(db, where, usedIndex)) {
        found.push_back(db.table[pos]);
    }

    if (found.empty()) {
        std::cout << "No matching records.\n";
    } else {
        printTable(found);
    }
    if (usedIndex.empty()) {
        std::cout << "(full scan: checked every record)\n";
    } else {
        std::cout << "(fast lookup: used the index on " << usedIndex << ")\n";
    }
}

size_t updateWhere(Database& db, const Record& where, const Record& values) {
    std::string usedIndex;
    std::vector<size_t> positions = findRecords(db, where, usedIndex);
    for (size_t pos : positions) {
        Record& record = db.table[pos];  // Record& so we change the real record, not a copy
        for (const auto& [key, value] : values) {
            auto index = db.indexes.find(key);
            if (index != db.indexes.end()) {
                // Move this record from its old value's list to the new one
                auto old = record.find(key);
                if (old != record.end()) removeFromIndex(index->second, old->second, pos);
                addToIndex(index->second, value, pos);
            }
            record[key] = value;
        }
    }
    return positions.size();
}

size_t deleteWhere(Database& db, const Record& where) {
    std::string usedIndex;
    std::vector<size_t> doomed = findRecords(db, where, usedIndex);
    if (doomed.empty()) return 0;

    // Build a new table of the records to keep, noting where each one moves to
    const size_t DELETED = db.table.size();
    std::vector<size_t> newPosition(db.table.size(), DELETED);
    Table kept;
    size_t next = 0;  // next entry of doomed, which is in ascending order
    for (size_t pos = 0; pos < db.table.size(); pos++) {
        if (next < doomed.size() && doomed[next] == pos) {
            next++;
        } else {
            newPosition[pos] = kept.size();
            kept.push_back(db.table[pos]);
        }
    }
    db.table = kept;

    // Records after a deleted one moved up, so correct the positions in every index
    for (auto& [field, index] : db.indexes) {
        for (auto entry = index.begin(); entry != index.end();) {
            std::vector<size_t> positions;
            for (size_t pos : entry->second) {
                if (newPosition[pos] != DELETED) positions.push_back(newPosition[pos]);
            }
            if (positions.empty()) {
                entry = index.erase(entry);
            } else {
                entry->second = positions;
                ++entry;
            }
        }
    }
    return doomed.size();
}

void createIndex(Database& db, const std::string& field) {
    if (db.indexes.count(field) > 0) {
        std::cout << "There is already an index on " << field << ".\n";
        return;
    }
    db.indexes[field] = buildIndex(db.table, field);
    std::cout << "Index built on " << field << ": " << db.indexes[field].size() << " different value(s).\n";
}

// Times the same lookups with and without an index, on generated data of growing size.
// It uses its own database, so the user's records are not touched.
void runBenchmark() {
    using Clock = std::chrono::steady_clock;
    using Microseconds = std::chrono::duration<double, std::micro>;
    const size_t LOOKUPS = 100;

    std::cout << "Average time for one SELECT WHERE name=... lookup (" << LOOKUPS << " lookups each):\n"
              << "| records | full scan (us) | index (us) | speedup |\n"
              << "|---------|----------------|------------|---------|\n";

    for (size_t size : {1000, 10000, 100000}) {
        Database db;
        db.indexes["name"] = {};
        for (size_t i = 0; i < size; i++) {
            insertRecord(db, {{"name", "name" + std::to_string(i)}, {"age", std::to_string(18 + i % 50)}});
        }

        double scanTime = 0;
        double indexTime = 0;
        for (size_t i = 0; i < LOOKUPS; i++) {
            Record where = {{"name", "name" + std::to_string(i * size / LOOKUPS)}};
            std::string usedIndex;

            auto start = Clock::now();
            std::vector<size_t> scanned = scanTable(db.table, where);
            auto middle = Clock::now();
            std::vector<size_t> indexed = findRecords(db, where, usedIndex);
            auto end = Clock::now();

            if (scanned != indexed) {
                std::cout << "Error: the index and the full scan disagree.\n";
                return;
            }
            scanTime += Microseconds(middle - start).count();
            indexTime += Microseconds(end - middle).count();
        }

        std::ostringstream speedup;
        speedup << std::fixed << std::setprecision(0) << scanTime / indexTime << "x";
        std::ostringstream row;
        row << std::fixed << std::setprecision(2) << std::right
            << "| " << std::setw(7) << size
            << " | " << std::setw(14) << scanTime / LOOKUPS
            << " | " << std::setw(10) << indexTime / LOOKUPS
            << " | " << std::setw(7) << speedup.str() << " |\n";
        std::cout << row.str();
    }
    std::cout << "Both methods returned the same records every time.\n";
}

// Carries out a command. QUIT is handled in main because it ends the loop.
void runCommand(const Command& command, Database& db) {
    switch (command.action) {
        case Action::Insert:
            insertRecord(db, command.values);
            std::cout << "1 record inserted.\n";
            break;
        case Action::SelectAll:
            selectAll(db.table);
            break;
        case Action::SelectWhere:
            selectWhere(db, command.where);
            break;
        case Action::Update:
            std::cout << updateWhere(db, command.where, command.values) << " record(s) updated.\n";
            break;
        case Action::Delete:
            std::cout << deleteWhere(db, command.where) << " record(s) deleted.\n";
            break;
        case Action::Index:
            createIndex(db, command.field);
            break;
        case Action::Benchmark:
            runBenchmark();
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

    Database db;
    if (!loadTable(SAVE_FILE, db.table)) {
        std::cout << "Fix or move the file, then start again. Nothing was changed.\n";
        return 1;
    }
    db.indexes[DEFAULT_INDEX] = buildIndex(db.table, DEFAULT_INDEX);

    std::string line;
    while (true) {
        std::cout << "datavault> ";
        if (!std::getline(std::cin, line)) break;

        std::vector<std::string> tokens = split(line);
        if (tokens.empty()) continue;

        Command command = parseCommand(tokens);
        if (command.action == Action::Quit) break;
        runCommand(command, db);
    }

    bool saved = saveTable(SAVE_FILE, db.table);
    std::cout << "Goodbye!\n";
    return saved ? 0 : 1;
}
