# DataVault

A simple database with a command-line interface, written in C++17. Records are kept in memory while it runs and saved to a text file when you quit.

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
- `runCommand` carries out a `Command` on the table.
- Invalid commands print an error and the program keeps running.

## Limits

- Values cannot contain spaces or `;`.
- Changes are saved on `QUIT`. Closing the window without it loses them.
