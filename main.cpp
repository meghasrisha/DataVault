#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

// DataVault: a small database with a command-line interface.
// Records live in memory while it runs and are saved to a text file on QUIT.

// A record is one row, e.g. {"name": "Asha", "age": "21"}.
using Record = std::map<std::string, std::string>;

// An index maps each value of one field to the positions of the records that have it,
// e.g. for name: {"Asha": [0, 4], "Ravi": [1]}. Positions are kept in ascending order.
using FieldIndex = std::unordered_map<std::string, std::vector<size_t>>;

const std::string SAVE_FILE = "datavault.txt";
const std::string DEFAULT_TABLE = "main";
const std::string DEFAULT_INDEX = "name";

// The records of one table plus every index on them. All changes go through this class,
// so the indexes cannot get out of step with the records.
class Table {
public:
    const std::vector<Record>& records() const { return records_; }

    void insert(const Record& record);
    size_t update(const Record& where, const Record& values);  // returns how many changed
    size_t remove(const Record& where);                        // returns how many were removed

    // Both return the positions of the matching records. scan checks every record. find uses
    // an index if it can, and sets usedIndex to its field, or to "" after a full scan.
    std::vector<size_t> scan(const Record& where) const;
    std::vector<size_t> find(const Record& where, std::string& usedIndex) const;

    bool hasIndex(const std::string& field) const { return indexes_.count(field) > 0; }
    size_t addIndex(const std::string& field);  // returns how many different values it has

private:
    std::vector<Record> records_;
    std::map<std::string, FieldIndex> indexes_ = {{DEFAULT_INDEX, {}}};  // keyed by field
};

// Every table by name, and the one that commands currently apply to.
struct Database {
    std::map<std::string, Table> tables = {{DEFAULT_TABLE, Table()}};
    std::string current = DEFAULT_TABLE;

    Table& table() { return tables.at(current); }
};

enum class Action {
    Insert, SelectAll, SelectWhere, Update, Delete,
    CreateTable, UseTable, ShowTables, Join,
    Index, Benchmark, Help, Quit, Invalid
};

// What the user asked for, after parsing. The parser fills this in and
// runCommand() carries it out, so neither needs to know how the other works.
struct Command {
    Action action = Action::Invalid;
    Record where;       // conditions that a record must match
    Record values;      // fields to insert, or fields to change
    std::string table;  // table to create, use or join
    std::string field;  // field to index or join on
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

// Table names are limited to characters that are safe in the save file's [name] lines.
bool isValidTableName(const std::string& name) {
    return !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_';
    });
}

// Reads: CREATE TABLE name, or USE TABLE name
bool parseTableName(const std::vector<std::string>& tokens, std::string& table, std::string& error) {
    if (tokens.size() != 3 || toUpper(tokens[1]) != "TABLE") {
        error = "use " + toUpper(tokens[0]) + " TABLE name.";
        return false;
    }
    if (!isValidTableName(tokens[2])) {
        error = "'" + tokens[2] + "' is not a valid table name. Use letters, digits and _ only.";
        return false;
    }
    table = tokens[2];
    return true;
}

bool isFieldName(const std::string& text) {
    return text.find_first_of("=;") == std::string::npos;
}

// Turns the words of one line into a Command. It never touches the database.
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
    } else if (name == "CREATE") {
        if (parseTableName(tokens, command.table, command.error)) command.action = Action::CreateTable;
    } else if (name == "USE") {
        if (parseTableName(tokens, command.table, command.error)) command.action = Action::UseTable;
    } else if (name == "SHOW") {
        if (tokens.size() == 2 && toUpper(tokens[1]) == "TABLES") {
            command.action = Action::ShowTables;
        } else {
            command.error = "use SHOW TABLES.";
        }
    } else if (name == "JOIN") {
        if (tokens.size() != 4 || toUpper(tokens[2]) != "ON" || !isFieldName(tokens[3])) {
            command.error = "use JOIN table ON field.";
        } else {
            command.table = tokens[1];
            command.field = tokens[3];
            command.action = Action::Join;
        }
    } else if (name == "INDEX") {
        if (tokens.size() != 2 || !isFieldName(tokens[1])) {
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

// ---------- Table: records and their indexes ----------

FieldIndex buildIndex(const std::vector<Record>& records, const std::string& field) {
    FieldIndex index;
    for (size_t pos = 0; pos < records.size(); pos++) {
        auto found = records[pos].find(field);
        if (found != records[pos].end()) index[found->second].push_back(pos);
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

std::vector<size_t> Table::scan(const Record& where) const {
    std::vector<size_t> found;
    for (size_t pos = 0; pos < records_.size(); pos++) {
        if (matches(records_[pos], where)) found.push_back(pos);
    }
    return found;
}

std::vector<size_t> Table::find(const Record& where, std::string& usedIndex) const {
    usedIndex = "";
    const std::vector<size_t>* candidates = nullptr;
    for (const auto& [field, value] : where) {
        auto index = indexes_.find(field);
        if (index == indexes_.end()) continue;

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
    if (candidates == nullptr) return scan(where);

    std::vector<size_t> found;
    for (size_t pos : *candidates) {
        if (matches(records_[pos], where)) found.push_back(pos);
    }
    return found;
}

size_t Table::addIndex(const std::string& field) {
    indexes_[field] = buildIndex(records_, field);
    return indexes_[field].size();
}

void Table::insert(const Record& record) {
    size_t pos = records_.size();
    records_.push_back(record);
    for (auto& [field, index] : indexes_) {
        auto found = record.find(field);
        if (found != record.end()) addToIndex(index, found->second, pos);
    }
}

size_t Table::update(const Record& where, const Record& values) {
    std::string usedIndex;
    std::vector<size_t> positions = find(where, usedIndex);
    for (size_t pos : positions) {
        Record& record = records_[pos];  // Record& so we change the real record, not a copy
        for (const auto& [key, value] : values) {
            auto index = indexes_.find(key);
            if (index != indexes_.end()) {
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

size_t Table::remove(const Record& where) {
    std::string usedIndex;
    std::vector<size_t> doomed = find(where, usedIndex);
    if (doomed.empty()) return 0;

    // Build a new list of the records to keep, noting where each one moves to
    const size_t DELETED = records_.size();
    std::vector<size_t> newPosition(records_.size(), DELETED);
    std::vector<Record> kept;
    size_t next = 0;  // next entry of doomed, which is in ascending order
    for (size_t pos = 0; pos < records_.size(); pos++) {
        if (next < doomed.size() && doomed[next] == pos) {
            next++;
        } else {
            newPosition[pos] = kept.size();
            kept.push_back(records_[pos]);
        }
    }
    records_ = kept;

    // Records after a deleted one moved up, so correct the positions in every index
    for (auto& [field, index] : indexes_) {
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

// ---------- Execution: Command -> result ----------

void printHelp() {
    std::cout << "Commands:\n"
              << "  INSERT key=value [key=value ...]              Add a record\n"
              << "  SELECT ALL                                    Show every record\n"
              << "  SELECT WHERE field=value                      Show matching records\n"
              << "  UPDATE WHERE field=value SET field2=value2    Change matching records\n"
              << "  DELETE WHERE field=value                      Remove matching records\n"
              << "  CREATE TABLE name                             Add a new, empty table\n"
              << "  USE TABLE name                                Switch to another table\n"
              << "  SHOW TABLES                                   List every table\n"
              << "  JOIN table ON field                           Combine records from two tables\n"
              << "  INDEX field                                   Make lookups on a field fast\n"
              << "  BENCHMARK                                     Time indexed and full-scan lookups\n"
              << "  HELP                                          Show this list\n"
              << "  QUIT                                          Save and exit\n"
              << "Add more conditions with AND, e.g. SELECT WHERE age=21 AND name=Asha\n";
}

// Prints records in aligned columns.
void printRecords(const std::vector<Record>& records) {
    // Pass 1: find every column and its widest text
    std::map<std::string, size_t> widths;
    for (const Record& record : records) {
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

    for (const Record& record : records) {
        for (const auto& [key, width] : widths) {
            auto found = record.find(key);
            std::string value = (found != record.end()) ? found->second : "";
            std::cout << "| " << std::setw(width) << value << " ";
        }
        std::cout << "|\n";
    }
    std::cout << records.size() << " record(s).\n";
}

void selectAll(const Table& table) {
    if (table.records().empty()) {
        std::cout << "The table is empty.\n";
        return;
    }
    printRecords(table.records());
}

void selectWhere(const Table& table, const Record& where) {
    std::string usedIndex;
    std::vector<Record> found;
    for (size_t pos : table.find(where, usedIndex)) {
        found.push_back(table.records()[pos]);
    }

    if (found.empty()) {
        std::cout << "No matching records.\n";
    } else {
        printRecords(found);
    }
    if (usedIndex.empty()) {
        std::cout << "(full scan: checked every record)\n";
    } else {
        std::cout << "(fast lookup: used the index on " << usedIndex << ")\n";
    }
}

void createIndex(Table& table, const std::string& field) {
    if (table.hasIndex(field)) {
        std::cout << "There is already an index on " << field << ".\n";
        return;
    }
    size_t values = table.addIndex(field);
    std::cout << "Index built on " << field << ": " << values << " different value(s).\n";
}

void createTable(Database& db, const std::string& name) {
    if (db.tables.count(name) > 0) {
        std::cout << "Error: there is already a table called " << name << ".\n";
        return;
    }
    db.tables[name] = Table();
    std::cout << "Table " << name << " created. Type USE TABLE " << name << " to switch to it.\n";
}

void useTable(Database& db, const std::string& name) {
    if (db.tables.count(name) == 0) {
        std::cout << "Error: there is no table called " << name << ". Type SHOW TABLES.\n";
        return;
    }
    db.current = name;
    std::cout << "Now using table " << name << ".\n";
}

void showTables(const Database& db) {
    for (const auto& [name, table] : db.tables) {
        std::cout << (name == db.current ? "* " : "  ") << name << ": "
                  << table.records().size() << " record(s)\n";
    }
}

// Pairs every record of left with every record of right that has the same value in field.
// If both tables have another field in common, right's one is renamed to rightName.field.
std::vector<Record> joinTables(const Table& left, const Table& right, const std::string& rightName,
                               const std::string& field) {
    std::set<std::string> leftFields;
    for (const Record& record : left.records()) {
        for (const auto& [key, value] : record) leftFields.insert(key);
    }

    // Indexing right first means it is read once, not once for every record of left
    FieldIndex rightIndex = buildIndex(right.records(), field);
    std::vector<Record> joined;
    for (const Record& leftRecord : left.records()) {
        auto shared = leftRecord.find(field);
        if (shared == leftRecord.end()) continue;
        auto partners = rightIndex.find(shared->second);
        if (partners == rightIndex.end()) continue;

        for (size_t pos : partners->second) {
            Record combined = leftRecord;
            for (const auto& [key, value] : right.records()[pos]) {
                if (key == field) continue;
                combined[leftFields.count(key) > 0 ? rightName + "." + key : key] = value;
            }
            joined.push_back(combined);
        }
    }
    return joined;
}

void runJoin(Database& db, const std::string& otherName, const std::string& field) {
    auto other = db.tables.find(otherName);
    if (other == db.tables.end()) {
        std::cout << "Error: there is no table called " << otherName << ". Type SHOW TABLES.\n";
        return;
    }
    std::vector<Record> joined = joinTables(db.table(), other->second, otherName, field);
    if (joined.empty()) {
        std::cout << "No matching records.\n";
        return;
    }
    printRecords(joined);
}

// Times the same lookups with and without an index, on generated data of growing size.
// It uses its own table, so the user's records are not touched.
void runBenchmark() {
    using Clock = std::chrono::steady_clock;
    using Microseconds = std::chrono::duration<double, std::micro>;
    const size_t LOOKUPS = 100;

    std::cout << "Average time for one SELECT WHERE name=... lookup (" << LOOKUPS << " lookups each):\n"
              << "| records | full scan (us) | index (us) | speedup |\n"
              << "|---------|----------------|------------|---------|\n";

    for (size_t size : {1000, 10000, 100000}) {
        Table table;
        for (size_t i = 0; i < size; i++) {
            table.insert({{"name", "name" + std::to_string(i)}, {"age", std::to_string(18 + i % 50)}});
        }

        double scanTime = 0;
        double indexTime = 0;
        for (size_t i = 0; i < LOOKUPS; i++) {
            Record where = {{"name", "name" + std::to_string(i * size / LOOKUPS)}};
            std::string usedIndex;

            auto start = Clock::now();
            std::vector<size_t> scanned = table.scan(where);
            auto middle = Clock::now();
            std::vector<size_t> indexed = table.find(where, usedIndex);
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
            db.table().insert(command.values);
            std::cout << "1 record inserted.\n";
            break;
        case Action::SelectAll:
            selectAll(db.table());
            break;
        case Action::SelectWhere:
            selectWhere(db.table(), command.where);
            break;
        case Action::Update:
            std::cout << db.table().update(command.where, command.values) << " record(s) updated.\n";
            break;
        case Action::Delete:
            std::cout << db.table().remove(command.where) << " record(s) deleted.\n";
            break;
        case Action::CreateTable:
            createTable(db, command.table);
            break;
        case Action::UseTable:
            useTable(db, command.table);
            break;
        case Action::ShowTables:
            showTables(db);
            break;
        case Action::Join:
            runJoin(db, command.table, command.field);
            break;
        case Action::Index:
            createIndex(db.table(), command.field);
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

// Writes a [name] line for each table, then one line per record, e.g. age=21;name=Asha
bool saveDatabase(const std::string& path, const Database& db) {
    std::ofstream file(path);
    for (const auto& [name, table] : db.tables) {
        file << "[" << name << "]\n";
        for (const Record& record : table.records()) {
            std::string separator;
            for (const auto& [key, value] : record) {
                file << separator << key << "=" << value;
                separator = ";";
            }
            file << "\n";
        }
    }
    file.close();
    return !file.fail();
}

// Reads one line of the save file. current is the table that records are being added to.
bool loadLine(const std::string& line, Database& db, std::string& current, std::string& error) {
    // A record always contains '=', so a line in brackets without one starts a table
    if (line.front() == '[' && line.back() == ']' && line.find('=') == std::string::npos) {
        current = line.substr(1, line.size() - 2);
        if (!isValidTableName(current)) {
            error = "'" + current + "' is not a valid table name.";
            return false;
        }
        db.tables[current];  // creates the table if it is not there yet
        return true;
    }

    Record record;
    std::istringstream fields(line);
    std::string field;
    while (std::getline(fields, field, ';')) {
        if (!addPair(field, record, error)) return false;
    }
    db.tables[current].insert(record);
    return true;
}

// Reads the save file into db. A missing file is fine: it means a first run.
// Returns false and sets error if the file is unreadable, so that QUIT cannot overwrite it.
bool loadDatabase(const std::string& path, Database& db, std::string& error) {
    if (!std::filesystem::exists(path)) return true;

    std::ifstream file(path);
    if (!file) {
        error = "could not open " + path + ".";
        return false;
    }

    // Files from before multiple tables have no [name] lines, so they load into this table
    std::string current = DEFAULT_TABLE;
    std::string line;
    size_t lineNumber = 0;
    while (std::getline(file, line)) {
        lineNumber++;
        line = trim(line);
        if (line.empty()) continue;
        if (!loadLine(line, db, current, error)) {
            error = path + ", line " + std::to_string(lineNumber) + ": " + error;
            return false;
        }
    }
    return true;
}

// Describes the database's size, e.g. "3 record(s) in 2 table(s)"
std::string describe(const Database& db) {
    size_t records = 0;
    for (const auto& [name, table] : db.tables) records += table.records().size();
    return std::to_string(records) + " record(s) in " + std::to_string(db.tables.size()) + " table(s)";
}

// ---------- Tests: run with --test ----------

// Three records used by most tests: Asha and Meena are 21, Ravi is 22.
Table sampleTable() {
    Table table;
    table.insert({{"name", "Asha"}, {"age", "21"}});
    table.insert({{"name", "Ravi"}, {"age", "22"}, {"city", "Hyderabad"}});
    table.insert({{"name", "Meena"}, {"age", "21"}, {"city", "Pune"}});
    return table;
}

bool testInsert() {
    Table table = sampleTable();
    return table.records().size() == 3 && table.records()[0] == Record{{"name", "Asha"}, {"age", "21"}};
}

bool testWhere() {
    Table table = sampleTable();
    std::string usedIndex;
    return table.find({{"age", "21"}}, usedIndex) == std::vector<size_t>{0, 2}
        && table.find({{"age", "21"}, {"name", "Meena"}}, usedIndex) == std::vector<size_t>{2}
        && table.find({{"age", "99"}}, usedIndex).empty()
        && table.find({{"country", "India"}}, usedIndex).empty();
}

bool testUpdate() {
    Table table = sampleTable();
    size_t changed = table.update({{"age", "21"}}, {{"city", "Delhi"}});
    return changed == 2
        && table.records()[0].at("city") == "Delhi"
        && table.records()[1].at("city") == "Hyderabad"
        && table.records()[2].at("city") == "Delhi"
        && table.records()[2].at("name") == "Meena";
}

bool testDelete() {
    Table table = sampleTable();
    return table.remove({{"name", "Nobody"}}) == 0
        && table.remove({{"age", "21"}}) == 2
        && table.records() == std::vector<Record>{{{"name", "Ravi"}, {"age", "22"}, {"city", "Hyderabad"}}};
}

// After inserts, updates and deletes, every indexed lookup must match a full scan.
bool testIndexMatchesScan() {
    Table table;
    table.addIndex("group");
    for (int i = 0; i < 200; i++) {
        table.insert({{"name", "name" + std::to_string(i % 50)}, {"group", std::to_string(i % 7)}});
    }
    table.update({{"group", "3"}}, {{"name", "renamed"}});
    table.update({{"name", "name5"}}, {{"group", "moved"}});
    table.remove({{"group", "1"}});

    std::vector<Record> queries = {{{"name", "renamed"}}, {{"group", "moved"}}, {{"group", "1"}},
                                   {{"group", "3"}}, {{"name", "renamed"}, {"group", "3"}}};
    for (int i = 0; i < 50; i++) queries.push_back({{"name", "name" + std::to_string(i)}});

    for (const Record& where : queries) {
        std::string usedIndex;
        if (table.find(where, usedIndex) != table.scan(where) || usedIndex.empty()) return false;
    }
    return table.scan({{"group", "1"}}).empty() && !table.scan({{"name", "renamed"}}).empty();
}

bool testTablesAreIndependent() {
    Database db;
    db.tables["students"].insert({{"name", "Asha"}});
    db.tables["courses"].insert({{"name", "DSA"}});
    db.tables["students"].remove({{"name", "Asha"}});
    return db.tables["students"].records().empty()
        && db.tables["courses"].records() == std::vector<Record>{{{"name", "DSA"}}};
}

bool testSaveAndLoad() {
    Database saved;
    saved.tables["students"] = sampleTable();
    saved.tables["courses"].insert({{"title", "DSA"}, {"note", "a=b"}});
    saved.tables["empty"];

    // Use the system's temporary folder so the user's own save file is never touched
    std::string path = (std::filesystem::temp_directory_path() / "datavault_test.txt").string();
    Database loaded;
    std::string error;
    bool worked = saveDatabase(path, saved) && loadDatabase(path, loaded, error);
    std::filesystem::remove(path);

    if (!worked || loaded.tables.size() != saved.tables.size()) return false;
    for (const auto& [name, table] : saved.tables) {
        if (loaded.tables[name].records() != table.records()) return false;
    }
    std::string usedIndex;  // the indexes must be rebuilt too
    return loaded.tables["students"].find({{"name", "Meena"}}, usedIndex) == std::vector<size_t>{2}
        && usedIndex == "name";
}

bool testJoin() {
    Table cities;
    cities.insert({{"city", "Pune"}, {"state", "Maharashtra"}, {"name", "Pune City"}});
    std::vector<Record> joined = joinTables(sampleTable(), cities, "cities", "city");
    return joined == std::vector<Record>{{{"name", "Meena"}, {"age", "21"}, {"city", "Pune"},
                                          {"state", "Maharashtra"}, {"cities.name", "Pune City"}}};
}

bool testBadCommands() {
    for (const char* line : {"INSERT name", "INSERT name=", "SELECT", "SELECT WHERE", "DELETE", "DROP x",
                             "UPDATE WHERE age=21", "CREATE TABLE", "CREATE TABLE a-b", "USE students",
                             "JOIN courses", "INDEX"}) {
        Command command = parseCommand(split(line));
        if (command.action != Action::Invalid || command.error.empty()) return false;
    }
    return true;
}

// Runs every test and prints PASS or FAIL for each. Returns true if all of them passed.
bool runTests() {
    const std::vector<std::pair<std::string, bool (*)()>> tests = {
        {"insert adds records", testInsert},
        {"WHERE finds only matching records", testWhere},
        {"UPDATE changes only matching records", testUpdate},
        {"DELETE removes only matching records", testDelete},
        {"indexed lookups match a full scan", testIndexMatchesScan},
        {"tables do not affect each other", testTablesAreIndependent},
        {"save and load restore every table", testSaveAndLoad},
        {"JOIN combines matching records", testJoin},
        {"bad commands give an error", testBadCommands},
    };

    size_t passed = 0;
    for (const auto& [name, test] : tests) {
        bool ok = test();
        if (ok) passed++;
        std::cout << (ok ? "PASS" : "FAIL") << "  " << name << "\n";
    }
    std::cout << passed << " of " << tests.size() << " tests passed.\n";
    return passed == tests.size();
}

int main(int argc, char* argv[]) {
    if (argc > 1) {
        if (argc == 2 && std::string(argv[1]) == "--test") return runTests() ? 0 : 1;
        std::cout << "Usage: datavault [--test]\n";
        return 1;
    }

    std::cout << "Welcome to DataVault! Type HELP to see the commands.\n";

    Database db;
    std::string error;
    if (!loadDatabase(SAVE_FILE, db, error)) {
        std::cout << "Error: " << error << "\nFix or move the file, then start again. Nothing was changed.\n";
        return 1;
    }
    if (std::filesystem::exists(SAVE_FILE)) {
        std::cout << "Loaded " << describe(db) << " from " << SAVE_FILE << ".\n";
    }

    std::string line;
    while (true) {
        std::cout << "datavault:" << db.current << "> ";
        if (!std::getline(std::cin, line)) break;

        std::vector<std::string> tokens = split(line);
        if (tokens.empty()) continue;

        Command command = parseCommand(tokens);
        if (command.action == Action::Quit) break;
        runCommand(command, db);
    }

    bool saved = saveDatabase(SAVE_FILE, db);
    if (saved) {
        std::cout << "Saved " << describe(db) << " to " << SAVE_FILE << ".\n";
    } else {
        std::cout << "Error: could not save to " << SAVE_FILE << ".\n";
    }
    std::cout << "Goodbye!\n";
    return saved ? 0 : 1;
}
