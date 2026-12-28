# DataVault

A simple database with a command-line interface, written in C++17. Records are kept in memory while it runs and saved to a text file when you quit. Hash indexes make lookups fast.

## Build and run

```powershell
g++ -std=c++17 -Wall -Wextra main.cpp -o datavault.exe
.\datavault.exe
```

## Commands

| Command | What it does |
|---|---|
| `INSERT key=value [key=value ...]` | Adds a record with any number of fields |
| `SELECT ALL` | Shows every record in an aligned table |
| `SELECT WHERE field=value` | Shows only the matching records |
| `UPDATE WHERE field=value SET field2=value2 [field3=value3 ...]` | Changes fields in the matching records |
| `DELETE WHERE field=value` | Removes the matching records |
| `INDEX field` | Builds an index so that lookups on that field are fast |
| `BENCHMARK` | Times indexed and full-scan lookups on generated data |
| `HELP` | Lists the commands |
| `QUIT` | Saves the table and exits |

- Any `WHERE` can have more conditions joined with `AND`, e.g. `SELECT WHERE age=21 AND name=Asha`.
- Commands work in any letter case. Field names and values must match exactly.
- `UPDATE` adds the field if a matching record does not have it yet.

## Example

```text
datavault> INSERT name=Asha age=21
1 record inserted.
datavault> INSERT name=Ravi age=22 city=Hyderabad
1 record inserted.
datavault> INSERT name=Meena age=21 city=Pune
1 record inserted.
datavault> SELECT WHERE age=21
| age | city | name  |
|-----|------|-------|
| 21  |      | Asha  |
| 21  | Pune | Meena |
2 record(s).
(full scan: checked every record)
datavault> INDEX age
Index built on age: 2 different value(s).
datavault> SELECT WHERE age=22
| age | city      | name |
|-----|-----------|------|
| 22  | Hyderabad | Ravi |
1 record(s).
(fast lookup: used the index on age)
datavault> UPDATE WHERE name=Asha SET city=Delhi
1 record(s) updated.
datavault> DELETE WHERE age=21 AND name=Meena
1 record(s) deleted.
datavault> SELECT ALL
| age | city      | name |
|-----|-----------|------|
| 21  | Delhi     | Asha |
| 22  | Hyderabad | Ravi |
2 record(s).
datavault> QUIT
Saved 2 record(s) to datavault.txt.
Goodbye!
```

## Indexing

An index is a `std::unordered_map` from each value of a field to the positions of the records that have it, e.g. `"Asha" -> [0, 4]`.

- `name` is indexed automatically. `INDEX field` adds an index on any other field, and several can exist at once.
- `SELECT`, `UPDATE` and `DELETE` use an index if the condition has an indexed field, and scan every record if not. When several indexes fit, the one with the fewest records to check is used.
- `INSERT`, `UPDATE` and `DELETE` update every index, so it always matches the data.
- Indexes are not saved. The `name` index is rebuilt on startup; run `INDEX field` again for others.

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

The table is saved to `datavault.txt` in the folder you run the program from, and loaded from there on the next start. Each line is one record, with `key=value` fields separated by `;`:

```text
age=21;city=Delhi;name=Asha
age=22;city=Hyderabad;name=Ravi
```

If the file has a line that cannot be read, the program shows the line number and stops without changing the file.

## How it works

- Each record is a `std::map<std::string, std::string>`, and the table is a `std::vector` of records.
- `parseCommand` turns a line of text into a `Command` struct. It never touches the table.
- `runCommand` carries out a `Command` on the database, which holds the table and its indexes.
- `findRecords` finds the matching records, using an index when there is one.
- Invalid commands print an error and the program keeps running.

## Limits

- Values cannot contain spaces or `;`.
- Changes are saved on `QUIT`. Closing the window without it loses them.
