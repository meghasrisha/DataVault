# DataVault

A simple in-memory database with a command-line interface, written in C++17.

## Build and run

```powershell
g++ -std=c++17 -Wall -Wextra main.cpp -o datavault.exe
.\datavault.exe
```

## Commands

Commands work in any letter case.

| Command | What it does |
|---|---|
| `INSERT key=value [key=value ...]` | Adds a record with any number of fields |
| `SELECT ALL` | Shows every record in an aligned table |
| `HELP` | Lists the commands |
| `QUIT` | Exits the program |

## Example

```text
datavault> INSERT name=Asha age=21
1 record inserted.
datavault> INSERT name=Ravi age=22 city=Hyderabad
1 record inserted.
datavault> SELECT ALL
| age | city      | name |
|-----|-----------|------|
| 21  |           | Asha |
| 22  | Hyderabad | Ravi |
2 record(s).
datavault> INSERT name
Error: 'name' is missing '='. Use key=value.
```

## How it works

- Each record is a `std::map<std::string, std::string>`.
- The table is a `std::vector` of records.
- Each line is split into words. The first word is the command.
- Invalid commands print an error and the program keeps running.

## Limits

- Values cannot contain spaces.
- Data is lost when the program closes.
