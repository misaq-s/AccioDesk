#pragma once

// SQL text of the view queries. Kept in a header so a test can run EXPLAIN QUERY PLAN on it.

#include "accio/core/ILibraryStore.h"

#include <QString>

namespace accio::index::detail {

/// The column a sort order sorts by, and the list index that serves it. The query names the index
/// (INDEXED BY), so the planner can never trade the ordered walk for a sort step.
struct OrderPlan {
    const char *column; ///< "skey", "mtime" or "size"
    bool descending;
};

inline OrderPlan orderPlan(core::SortOrder order)
{
    switch (order) {
    case core::SortOrder::NameAscending:
        return {"skey", false};
    case core::SortOrder::NameDescending:
        return {"skey", true};
    case core::SortOrder::NewestFirst:
        return {"mtime", true};
    case core::SortOrder::OldestFirst:
        return {"mtime", false};
    case core::SortOrder::LargestFirst:
        return {"size", true};
    case core::SortOrder::SmallestFirst:
        return {"size", false};
    }
    return {"skey", false};
}

/// Name of the list index for an order: "idx_entries_cat_<column>" or "idx_entries_all_<column>".
inline QString indexName(bool allFiles, core::SortOrder order)
{
    return QStringLiteral("idx_entries_%1_%2")
        .arg(allFiles ? QStringLiteral("all") : QStringLiteral("cat"), QLatin1String(orderPlan(order).column));
}

inline QString filterSql(bool allFiles, bool withSince)
{
    // "cat <> 0" is written exactly as in the partial indexes so SQLite can use them.
    QString sql = allFiles ? QStringLiteral("cat <> 0") : QStringLiteral("cat = ?");
    if (withSince)
        sql += QStringLiteral(" AND mtime >= ?");
    return sql;
}

/// Window query. Binds in this order: (category,) (since,) key, id, limit. The key is a BLOB for the name
/// orders and an integer for the others.
inline QString windowSql(bool allFiles, core::SortOrder order, bool withSince)
{
    const OrderPlan p = orderPlan(order);
    const QString col = QLatin1String(p.column);
    const QString dir = p.descending ? QStringLiteral(" DESC") : QString();
    return QStringLiteral("SELECT id, vol, name, size, mtime, cat, flags FROM entries INDEXED BY %1 WHERE %2 "
                          "AND (%3, id) %4 (?, ?) ORDER BY %3%5, id%5 LIMIT ?")
        .arg(indexName(allFiles, order), filterSql(allFiles, withSince), col,
             p.descending ? QStringLiteral("<=") : QStringLiteral(">="), dir);
}

/// Window from the start of the view (no key condition). Binds (category,) (since,) limit.
inline QString windowFromStartSql(bool allFiles, core::SortOrder order, bool withSince)
{
    const OrderPlan p = orderPlan(order);
    const QString col = QLatin1String(p.column);
    const QString dir = p.descending ? QStringLiteral(" DESC") : QString();
    return QStringLiteral("SELECT id, vol, name, size, mtime, cat, flags FROM entries INDEXED BY %1 WHERE %2 "
                          "ORDER BY %3%4, id%4 LIMIT ?")
        .arg(indexName(allFiles, order), filterSql(allFiles, withSince), col, dir);
}

/// Row count of a view with a date filter, served by the date index. Binds (category,) since.
inline QString countSinceSql(bool allFiles)
{
    return QStringLiteral("SELECT COUNT(*) FROM entries INDEXED BY %1 WHERE %2")
        .arg(indexName(allFiles, core::SortOrder::NewestFirst), filterSql(allFiles, true));
}

/// Refresh query: one ordered pass over the index. Binds (category,) (since).
inline QString passSql(bool allFiles, core::SortOrder order, bool withSince)
{
    const OrderPlan p = orderPlan(order);
    const QString col = QLatin1String(p.column);
    const QString dir = p.descending ? QStringLiteral(" DESC") : QString();
    return QStringLiteral("SELECT %1, id FROM entries INDEXED BY %2 WHERE %3 ORDER BY %1%4, id%4")
        .arg(col, indexName(allFiles, order), filterSql(allFiles, withSince), dir);
}

} // namespace accio::index::detail
