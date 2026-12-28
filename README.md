# DataVault

A small database engine with a command-line interface, written from scratch in C++17 with no external libraries.

- Several named tables, each with records that can have any fields
- `SELECT`, `UPDATE` and `DELETE` with `WHERE` conditions, and a simple `JOIN`
- Hash indexes for fast lookups, with a built-in benchmark
- Saves everything to a readable text file
- Built-in automated tests

## Build and run

```powershell
g++ -std=c++17 -Wall -Wextra main.cpp -o datavault.exe
.\datavault.exe
```

## Run the tests

```powershell
.\datavault.exe --test
```

This runs nine test functions, prints `PASS` or `FAIL` for each, and exits with code 1 if any fail. They cover insert, `WHERE`, update, delete, index correctness, separate tables, saving and loading, `JOIN`, and invalid commands. The tests do not touch your saved data.

## Commands

### Records

These apply to the current table, which is shown in the prompt.

| Command | What it does |
|---|---|
| `INSERT key=value [key=value ...]` | Adds a record with any number of fields |
| `SELECT ALL` | Shows every record in aligned columns |
| `SELECT WHERE field=value` | Shows only the matching records |
| `UPDATE WHERE field=value SET field2=value2 [field3=value3 ...]` | Changes fields in the matching records |
| `DELETE WHERE field=value` | Removes the matching records |

### Tables

| Command | What it does |
|---|---|
| `CREATE TABLE name` | Adds a new, empty table |
| `USE TABLE name` | Switches the current table |
| `SHOW TABLES` | Lists every table and marks the current one with `*` |
| `JOIN table ON field` | Combines records of the current table and another one that have the same value in a field |

### Other

| Command | What it does |
|---|---|
| `INDEX field` | Builds an index on the current table so that lookups on that field are fast |
| `BENCHMARK` | Times indexed and full-scan lookups on generated data |
| `HELP` | Lists the commands |
| `QUIT` | Saves every table and exits |

- Any `WHERE` can have more conditions joined with `AND`, e.g. `SELECT WHERE age=21 AND name=Asha`.
- Commands work in any letter case. Table names, field names and values must match exactly.
- `UPDATE` adds the field if a matching record does not have it yet.
- The program starts in a table called `main`, so you can use it without creating any tables.
- `JOIN` leaves out records with no match. If both tables have another field with the same name, the second one is shown as `table.field`.

## Example

```text
datavault:main> CREATE TABLE students
Table students created. Type USE TABLE students to switch to it.
datavault:main> USE TABLE students
Now using table students.
datavault:students> INSERT student_id=1 name=Asha age=21
1 record inserted.
datavault:students> INSERT student_id=2 name=Ravi age=22
1 record inserted.
datavault:students> SELECT WHERE name=Asha
| age | name | student_id |
|-----|------|------------|
| 21  | Asha | 1          |
1 record(s).
(fast lookup: used the index on name)
datavault:students> UPDATE WHERE name=Ravi SET age=23
1 record(s) updated.
datavault:students> CREATE TABLE courses
Table courses created. Type USE TABLE courses to switch to it.
datavault:students> USE TABLE courses
Now using table courses.
datavault:courses> INSERT student_id=1 course=DSA
1 record inserted.
datavault:courses> INSERT student_id=2 course=Maths
1 record inserted.
datavault:courses> USE TABLE students
Now using table students.
datavault:students> JOIN courses ON student_id
| age | course | name | student_id |
|-----|--------|------|------------|
| 21  | DSA    | Asha | 1          |
| 23  | Maths  | Ravi | 2          |
2 record(s).
datavault:students> QUIT
Saved 4 record(s) in 3 table(s) to datavault.txt.
Goodbye!
```

## Architecture

```text
Database                  every table by name, and which one is current
 +-- Table                one per CREATE TABLE
      +-- records         std::vector of Record
      |    +-- Record     std::map from field name to value
      +-- indexes         one FieldIndex per indexed field
           +-- FieldIndex std::unordered_map from value to record positions
```

Each command goes through two steps:

1. `parseCommand` turns a line of text into a `Command` struct. It never touches the data.
2. `runCommand` carries out the `Command` on the `Database`.

Records can only be changed through the `Table` class, which updates the indexes at the same time, so the two cannot get out of step.

## Indexing

An index maps each value of a field to the positions of the records that have it, e.g. `"Asha" -> [0, 4]`.

- `name` is indexed automatically in every table. `INDEX field` adds an index on any other field, and several can exist at once.
- `SELECT`, `UPDATE` and `DELETE` use an index if the condition has an indexed field, and scan every record if not. When several indexes fit, the one with the fewest records to check is used.
- Indexes are not saved. The `name` indexes are rebuilt on startup; run `INDEX field` again for others.

### Why is the indexed lookup faster?

Without an index, the program compares the condition with every record, so ten times more records means about ten times more work. With an index, it hashes the value and goes almost straight to the list of matching positions, so it only looks at those few records however big the table is. The cost is extra memory for the index and a little extra work on every change to keep it up to date.

### Timing

Output of `BENCHMARK` on my computer. Exact times vary between runs and computers:

```text
| records | full scan (us) | index (us) | speedup |
|---------|----------------|------------|---------|
|    1000 |         204.86 |       1.29 |    159x |
|   10000 |        2085.52 |       3.56 |    586x |
|  100000 |       21442.72 |       9.92 |   2161x |
```

Each time is the average of 100 lookups, in microseconds. The benchmark uses its own data and does not touch your records.

## File format

All tables are saved to one file, `datavault.txt`, in the folder you run the program from. They are loaded from there on the next start.

```text
[courses]
course=DSA;student_id=1
course=Maths;student_id=2
[main]
[students]
age=21;name=Asha;student_id=1
age=23;name=Ravi;student_id=2
```

- A line with a name in square brackets starts a table. The records after it belong to that table.
- Every other line is one record, with `key=value` fields separated by `;`.
- Records before the first table line go into `main`, so files from older versions still load.
- If a line cannot be read, the program shows its number and stops without changing the file.

## Limits

- Values cannot contain spaces or `;`.
- Table names can only contain letters, digits and `_`.
- Changes are saved on `QUIT`. Closing the window without it loses them.
