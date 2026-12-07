#pragma once

// One SQLite connection with a unique name. Owned by exactly one writer or reader (and its views).

#include <QSqlDatabase>
#include <QString>

namespace accio::index::detail {

class Connection {
public:
    Connection() = default;
    ~Connection();
    Connection(const Connection &) = delete;
    Connection &operator=(const Connection &) = delete;

    /// Opens the file and sets the pragmas every connection needs (not the journal mode).
    bool open(const QString &file, bool readOnly);

    /// Switches the database to write-ahead logging (writer only).
    bool enableWal();

    QSqlDatabase &db() { return m_db; }

    /// Runs a statement without bound values; false on error.
    bool exec(const QString &sql);

private:
    QString m_name;
    QSqlDatabase m_db;
};

} // namespace accio::index::detail
