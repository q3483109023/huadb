#include "optimizer/optimizer.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "catalog/column_list.h"
#include "common/constants.h"
#include "operators/expressions/column_value.h"
#include "operators/expressions/comparison.h"
#include "operators/expressions/const.h"
#include "operators/expressions/logic.h"
#include "operators/filter_operator.h"
#include "operators/merge_join_operator.h"
#include "operators/nested_loop_join_operator.h"
#include "operators/orderby_operator.h"
#include "operators/projection_operator.h"
#include "operators/seqscan_operator.h"

namespace huadb {
namespace {

std::string GetTableNameFromColumn(const std::string &column_name) {
  const auto dot = column_name.find('.');
  return dot == std::string::npos ? std::string{} : column_name.substr(0, dot);
}

std::string GetColumnNameFromColumn(const std::string &column_name) {
  const auto dot = column_name.find('.');
  return dot == std::string::npos ? column_name : column_name.substr(dot + 1);
}

bool IsColumnValue(const std::shared_ptr<OperatorExpression> &expr) {
  return expr && expr->GetExprType() == OperatorExpressionType::COLUMN_VALUE;
}

bool IsTrueConstant(const std::shared_ptr<OperatorExpression> &expr) {
  if (!expr || expr->GetExprType() != OperatorExpressionType::CONST) {
    return false;
  }
  auto constant = std::dynamic_pointer_cast<Const>(expr);
  return constant && constant->value_.GetType() == Type::BOOL && !constant->value_.IsNull() &&
         constant->value_.GetValue<bool>();
}

ComparisonType ReverseComparison(ComparisonType type) {
  switch (type) {
    case ComparisonType::LESS:
      return ComparisonType::GREATER;
    case ComparisonType::LESS_EQUAL:
      return ComparisonType::GREATER_EQUAL;
    case ComparisonType::GREATER:
      return ComparisonType::LESS;
    case ComparisonType::GREATER_EQUAL:
      return ComparisonType::LESS_EQUAL;
    default:
      return type;
  }
}

ComparisonType NegateComparison(ComparisonType type) {
  switch (type) {
    case ComparisonType::EQUAL:
      return ComparisonType::NOT_EQUAL;
    case ComparisonType::NOT_EQUAL:
      return ComparisonType::EQUAL;
    case ComparisonType::LESS:
      return ComparisonType::GREATER_EQUAL;
    case ComparisonType::LESS_EQUAL:
      return ComparisonType::GREATER;
    case ComparisonType::GREATER:
      return ComparisonType::LESS_EQUAL;
    case ComparisonType::GREATER_EQUAL:
      return ComparisonType::LESS;
    case ComparisonType::BETWEEN:
      return ComparisonType::NOT_BETWEEN;
    case ComparisonType::NOT_BETWEEN:
      return ComparisonType::BETWEEN;
    case ComparisonType::IN:
      return ComparisonType::NOT_IN;
    case ComparisonType::NOT_IN:
      return ComparisonType::IN;
    case ComparisonType::LIKE:
      return ComparisonType::NOT_LIKE;
    case ComparisonType::NOT_LIKE:
      return ComparisonType::LIKE;
  }
  return type;
}

std::shared_ptr<OperatorExpression> NormalizePredicate(const std::shared_ptr<OperatorExpression> &expr,
                                                        bool negate = false) {
  if (!expr) {
    return nullptr;
  }

  if (expr->GetExprType() == OperatorExpressionType::LOGIC) {
    auto logic = std::dynamic_pointer_cast<Logic>(expr);
    if (!logic) {
      return expr;
    }
    const auto logic_type = logic->GetLogicType();
    if (logic_type == LogicType::NOT) {
      return NormalizePredicate(expr->children_[0], !negate);
    }
    LogicType normalized_type = logic_type;
    if (negate) {
      normalized_type = (logic_type == LogicType::AND) ? LogicType::OR : LogicType::AND;
    }
    auto left = NormalizePredicate(expr->children_[0], negate);
    auto right = NormalizePredicate(expr->children_[1], negate);
    return std::make_shared<Logic>(normalized_type, std::move(left), std::move(right));
  }

  if (expr->GetExprType() == OperatorExpressionType::COMPARISON) {
    auto comparison = std::dynamic_pointer_cast<Comparison>(expr);
    if (!comparison || expr->children_.size() != 2) {
      return expr;
    }
    auto left = NormalizePredicate(expr->children_[0]);
    auto right = NormalizePredicate(expr->children_[1]);
    auto type = comparison->GetComparisonType();
    if (negate) {
      type = NegateComparison(type);
    }
    // The planner normally emits column-value comparisons. Canonicalize a
    // constant/column reversed comparison so pushdown only checks one shape.
    if (!IsColumnValue(left) && IsColumnValue(right)) {
      std::swap(left, right);
      type = ReverseComparison(type);
    }
    return std::make_shared<Comparison>(type, std::move(left), std::move(right));
  }

  if (negate && expr->GetExprType() == OperatorExpressionType::CONST) {
    auto constant = std::dynamic_pointer_cast<Const>(expr);
    if (constant && constant->value_.GetType() == Type::BOOL && !constant->value_.IsNull()) {
      return std::make_shared<Const>(Value(!constant->value_.GetValue<bool>()));
    }
  }
  return expr;
}

void FlattenAnd(const std::shared_ptr<OperatorExpression> &expr,
                std::vector<std::shared_ptr<OperatorExpression>> &predicates) {
  if (expr && expr->GetExprType() == OperatorExpressionType::LOGIC) {
    auto logic = std::dynamic_pointer_cast<Logic>(expr);
    if (logic && logic->GetLogicType() == LogicType::AND && expr->children_.size() == 2) {
      FlattenAnd(expr->children_[0], predicates);
      FlattenAnd(expr->children_[1], predicates);
      return;
    }
  }
  if (expr) {
    predicates.push_back(expr);
  }
}

void CollectReferencedTables(const std::shared_ptr<OperatorExpression> &expr,
                              std::unordered_set<std::string> &tables) {
  if (!expr) {
    return;
  }
  if (expr->GetExprType() == OperatorExpressionType::COLUMN_VALUE) {
    auto column = std::dynamic_pointer_cast<ColumnValue>(expr);
    if (column) {
      const auto table_name = GetTableNameFromColumn(column->name_);
      if (!table_name.empty()) {
        tables.insert(table_name);
      }
    }
  }
  for (const auto &child : expr->children_) {
    CollectReferencedTables(child, tables);
  }
}

void CollectSubtreeTables(const std::shared_ptr<Operator> &plan, std::unordered_set<std::string> &tables) {
  if (!plan) {
    return;
  }
  if (plan->GetType() == OperatorType::SEQSCAN) {
    auto scan = std::dynamic_pointer_cast<SeqScanOperator>(plan);
    if (scan) {
      tables.insert(scan->GetTableNameOrAlias());
    }
    return;
  }
  for (const auto &child : plan->children_) {
    CollectSubtreeTables(child, tables);
  }
}

std::shared_ptr<OperatorExpression> RemapExpression(const std::shared_ptr<OperatorExpression> &expr,
                                                    const ColumnList &left_columns,
                                                    const ColumnList *right_columns = nullptr) {
  if (!expr) {
    return nullptr;
  }
  if (expr->GetExprType() == OperatorExpressionType::COLUMN_VALUE) {
    auto column = std::dynamic_pointer_cast<ColumnValue>(expr);
    if (!column) {
      return expr;
    }
    if (auto index = left_columns.TryGetColumnIndex(column->name_)) {
      const auto &definition = left_columns.GetColumn(*index);
      return std::make_shared<ColumnValue>(*index, definition.type_, column->name_, definition.GetMaxSize(), true);
    }
    if (right_columns) {
      if (auto index = right_columns->TryGetColumnIndex(column->name_)) {
        const auto &definition = right_columns->GetColumn(*index);
        return std::make_shared<ColumnValue>(*index, definition.type_, column->name_, definition.GetMaxSize(), false);
      }
    }
    return expr;
  }
  if (expr->GetExprType() == OperatorExpressionType::COMPARISON) {
    auto comparison = std::dynamic_pointer_cast<Comparison>(expr);
    if (comparison && expr->children_.size() == 2) {
      auto left = RemapExpression(expr->children_[0], left_columns, right_columns);
      auto right = RemapExpression(expr->children_[1], left_columns, right_columns);
      return std::make_shared<Comparison>(comparison->GetComparisonType(), std::move(left), std::move(right));
    }
  }
  if (expr->GetExprType() == OperatorExpressionType::LOGIC) {
    auto logic = std::dynamic_pointer_cast<Logic>(expr);
    if (logic && !expr->children_.empty()) {
      if (logic->GetLogicType() == LogicType::NOT) {
        return std::make_shared<Logic>(LogicType::NOT,
                                       RemapExpression(expr->children_[0], left_columns, right_columns));
      }
      if (expr->children_.size() == 2) {
        return std::make_shared<Logic>(logic->GetLogicType(),
                                       RemapExpression(expr->children_[0], left_columns, right_columns),
                                       RemapExpression(expr->children_[1], left_columns, right_columns));
      }
    }
  }
  if (expr->GetExprType() == OperatorExpressionType::CONST) {
    auto constant = std::dynamic_pointer_cast<Const>(expr);
    if (constant) {
      return std::make_shared<Const>(constant->value_);
    }
  }
  // Non-column leaf/expression types retain their original semantics. Lab 5's
  // pushdown predicates and join keys are atomic comparisons over columns.
  return expr;
}

std::shared_ptr<OperatorExpression> AndExpressions(const std::vector<std::shared_ptr<OperatorExpression>> &expressions) {
  if (expressions.empty()) {
    return nullptr;
  }
  auto result = expressions.front();
  for (size_t i = 1; i < expressions.size(); ++i) {
    result = std::make_shared<Logic>(LogicType::AND, std::move(result), expressions[i]);
  }
  return result;
}

bool IsSubset(const std::unordered_set<std::string> &subset, const std::unordered_set<std::string> &superset) {
  if (subset.empty()) {
    return false;
  }
  for (const auto &name : subset) {
    if (superset.find(name) == superset.end()) {
      return false;
    }
  }
  return true;
}

bool PushPredicateToSubtree(std::shared_ptr<Operator> &plan,
                            const std::shared_ptr<OperatorExpression> &predicate,
                            const std::unordered_set<std::string> &referenced_tables) {
  if (!plan || referenced_tables.empty()) {
    return false;
  }

  if (plan->GetType() == OperatorType::SEQSCAN) {
    auto scan = std::dynamic_pointer_cast<SeqScanOperator>(plan);
    if (!scan || referenced_tables.size() != 1 ||
        referenced_tables.find(scan->GetTableNameOrAlias()) == referenced_tables.end()) {
      return false;
    }
    auto mapped = RemapExpression(predicate, plan->OutputColumns());
    plan = std::make_shared<FilterOperator>(std::make_shared<ColumnList>(plan->OutputColumns()), plan,
                                            std::move(mapped));
    return true;
  }

  if (plan->GetType() == OperatorType::NESTEDLOOP && plan->children_.size() == 2) {
    std::unordered_set<std::string> left_tables;
    std::unordered_set<std::string> right_tables;
    CollectSubtreeTables(plan->children_[0], left_tables);
    CollectSubtreeTables(plan->children_[1], right_tables);
    if (IsSubset(referenced_tables, left_tables)) {
      return PushPredicateToSubtree(plan->children_[0], predicate, referenced_tables);
    }
    if (IsSubset(referenced_tables, right_tables)) {
      return PushPredicateToSubtree(plan->children_[1], predicate, referenced_tables);
    }
    if (IsSubset(referenced_tables, left_tables) == false && IsSubset(referenced_tables, right_tables) == false) {
      bool spans_both = true;
      for (const auto &table : referenced_tables) {
        if (left_tables.find(table) == left_tables.end() && right_tables.find(table) == right_tables.end()) {
          spans_both = false;
          break;
        }
      }
      bool has_left = false;
      bool has_right = false;
      for (const auto &table : referenced_tables) {
        has_left = has_left || left_tables.find(table) != left_tables.end();
        has_right = has_right || right_tables.find(table) != right_tables.end();
      }
      if (spans_both && has_left && has_right) {
        auto join = std::dynamic_pointer_cast<NestedLoopJoinOperator>(plan);
        if (!join || join->join_type_ != JoinType::INNER) {
          return false;
        }
        auto mapped = RemapExpression(predicate, plan->children_[0]->OutputColumns(),
                                      &plan->children_[1]->OutputColumns());
        if (join->join_condition_ && !IsTrueConstant(join->join_condition_)) {
          join->join_condition_ = std::make_shared<Logic>(LogicType::AND, join->join_condition_, std::move(mapped));
        } else {
          // Replace the placeholder TRUE condition used by CROSS JOIN. This
          // keeps EXPLAIN output canonical and avoids carrying a redundant
          // conjunction into join ordering.
          join->join_condition_ = std::move(mapped);
        }
        return true;
      }
    }
    return false;
  }

  // Traverse unary wrappers (e.g. a projection or filter) without crossing an
  // operator that changes the row shape in an unknown way.
  if (plan->children_.size() == 1) {
    return PushPredicateToSubtree(plan->children_[0], predicate, referenced_tables);
  }
  return false;
}

struct JoinEdge {
  std::shared_ptr<OperatorExpression> expression;
  std::string left_table;
  std::string left_column;
  std::string right_table;
  std::string right_column;
};

void FlattenJoinTree(const std::shared_ptr<Operator> &plan, std::vector<std::shared_ptr<Operator>> &leaves,
                     std::vector<std::shared_ptr<OperatorExpression>> &join_predicates) {
  if (plan && plan->GetType() == OperatorType::NESTEDLOOP && plan->children_.size() == 2) {
    auto join = std::dynamic_pointer_cast<NestedLoopJoinOperator>(plan);
    if (!join || join->join_type_ != JoinType::INNER) {
      leaves.push_back(plan);
      return;
    }
    if (join->join_condition_) {
      std::vector<std::shared_ptr<OperatorExpression>> predicates;
      FlattenAnd(join->join_condition_, predicates);
      join_predicates.insert(join_predicates.end(), predicates.begin(), predicates.end());
    }
    FlattenJoinTree(plan->children_[0], leaves, join_predicates);
    FlattenJoinTree(plan->children_[1], leaves, join_predicates);
    return;
  }
  leaves.push_back(plan);
}

bool ExtractJoinEdge(const std::shared_ptr<OperatorExpression> &expr, JoinEdge &edge) {
  if (!expr || expr->GetExprType() != OperatorExpressionType::COMPARISON || expr->children_.size() != 2) {
    return false;
  }
  auto comparison = std::dynamic_pointer_cast<Comparison>(expr);
  auto left_column = std::dynamic_pointer_cast<ColumnValue>(expr->children_[0]);
  auto right_column = std::dynamic_pointer_cast<ColumnValue>(expr->children_[1]);
  if (!comparison || !left_column || !right_column ||
      comparison->GetComparisonType() != ComparisonType::EQUAL) {
    return false;
  }
  edge.left_table = GetTableNameFromColumn(left_column->name_);
  edge.left_column = GetColumnNameFromColumn(left_column->name_);
  edge.right_table = GetTableNameFromColumn(right_column->name_);
  edge.right_column = GetColumnNameFromColumn(right_column->name_);
  if (edge.left_table.empty() || edge.right_table.empty() || edge.left_table == edge.right_table) {
    return false;
  }
  edge.expression = expr;
  return true;
}

void AppendColumns(ColumnList &target, const ColumnList &source) {
  for (const auto &column : source.GetColumns()) {
    target.AddColumn(column);
  }
}

struct LeafInfo {
  std::shared_ptr<Operator> plan;
  std::string alias;
  std::string table_name;
  double cardinality = 1.0;
  size_t degree = 0;
};

bool GetLeafInfo(const std::shared_ptr<Operator> &plan, Catalog &catalog, LeafInfo &leaf) {
  if (!plan) {
    return false;
  }
  auto scan_plan = plan;
  while (scan_plan && scan_plan->GetType() == OperatorType::FILTER && scan_plan->children_.size() == 1) {
    scan_plan = scan_plan->children_[0];
  }
  auto scan = (scan_plan && scan_plan->GetType() == OperatorType::SEQSCAN)
                  ? std::dynamic_pointer_cast<SeqScanOperator>(scan_plan)
                  : nullptr;
  if (!scan) {
    return false;
  }
  leaf.plan = plan;
  leaf.alias = scan->GetTableNameOrAlias();
  leaf.table_name = scan->GetTableName();
  const uint32_t cardinality = catalog.GetCardinality(leaf.table_name);
  leaf.cardinality = cardinality == INVALID_CARDINALITY ? 1000000.0 : std::max(1U, cardinality);
  return true;
}

uint32_t GetDistinct(Catalog &catalog, const std::string &table_name, const std::string &column_name) {
  const uint32_t distinct = catalog.GetDistinct(table_name, column_name);
  return distinct == INVALID_DISTINCT || distinct == 0 ? 1 : distinct;
}

}  // namespace

Optimizer::Optimizer(Catalog &catalog, JoinOrderAlgorithm join_order_algorithm, bool enable_projection_pushdown, bool trace)
    : trace_enabled_(trace), catalog_(catalog),
      join_order_algorithm_(join_order_algorithm),
      enable_projection_pushdown_(enable_projection_pushdown) {}

std::shared_ptr<Operator> Optimizer::Optimize(std::shared_ptr<Operator> plan) {
  trace_.clear();
  auto stage = [&](const std::string &name, auto transform) {
    const auto before = trace_enabled_ ? plan->ToString() : std::string{};
    plan = transform(std::move(plan));
    if (trace_enabled_) {
      trace_ += name + (before == plan->ToString() ? ": unchanged\n" : ": changed\n");
      if (before != plan->ToString()) trace_ += "Before:\n" + before + "\nAfter:\n" + plan->ToString() + "\n";
    }
  };
  stage("Predicate normalization and splitting", [&](auto p) { return SplitPredicates(std::move(p)); });
  stage("Predicate pushdown", [&](auto p) { return PushDown(std::move(p)); });
  stage("Join reorder", [&](auto p) { return ReorderJoin(std::move(p)); });
  return plan;
}

std::shared_ptr<Operator> Optimizer::SplitPredicates(std::shared_ptr<Operator> plan) {
  if (!plan) {
    return plan;
  }
  for (auto &child : plan->children_) {
    child = SplitPredicates(std::move(child));
  }
  if (plan->GetType() != OperatorType::FILTER) {
    return plan;
  }

  auto filter = std::dynamic_pointer_cast<FilterOperator>(plan);
  if (!filter || !filter->predicate_) {
    return plan;
  }
  filter->predicate_ = NormalizePredicate(filter->predicate_);
  std::vector<std::shared_ptr<OperatorExpression>> predicates;
  FlattenAnd(filter->predicate_, predicates);
  if (predicates.size() <= 1) {
    return plan;
  }

  std::shared_ptr<Operator> child = plan->children_[0];
  for (const auto &predicate : predicates) {
    child = std::make_shared<FilterOperator>(std::make_shared<ColumnList>(child->OutputColumns()), child, predicate);
  }
  return child;
}

std::shared_ptr<Operator> Optimizer::PushDown(std::shared_ptr<Operator> plan) {
  if (!plan) {
    return plan;
  }
  switch (plan->GetType()) {
    case OperatorType::FILTER:
      return PushDownFilter(std::move(plan));
    case OperatorType::PROJECTION:
      return PushDownProjection(std::move(plan));
    case OperatorType::NESTEDLOOP:
      return PushDownJoin(std::move(plan));
    case OperatorType::SEQSCAN:
      return PushDownSeqScan(std::move(plan));
    default:
      for (auto &child : plan->children_) {
        child = PushDown(std::move(child));
      }
      return plan;
  }
}

std::shared_ptr<Operator> Optimizer::PushDownFilter(std::shared_ptr<Operator> plan) {
  auto filter = std::dynamic_pointer_cast<FilterOperator>(plan);
  if (!filter || plan->children_.empty()) {
    return plan;
  }
  std::unordered_set<std::string> referenced_tables;
  CollectReferencedTables(filter->predicate_, referenced_tables);
  // Process an inner filter first. SplitPredicates creates a filter chain;
  // descending into that chain before moving the current predicate prevents
  // the inner filters from being accidentally retained above the join.
  auto child = PushDown(std::move(plan->children_[0]));
  if (PushPredicateToSubtree(child, filter->predicate_, referenced_tables)) {
    // The subtree was already recursively optimized above. The helper only
    // inserts final scan filters or augments a join predicate, so do not walk
    // it again (which would repeatedly push a filter over its scan).
    return child;
  }
  plan->children_[0] = std::move(child);
  return plan;
}

std::shared_ptr<Operator> Optimizer::PushDownProjection(std::shared_ptr<Operator> plan) {
  if (!plan->children_.empty()) {
    plan->children_[0] = PushDown(std::move(plan->children_[0]));
  }
  return plan;
}

std::shared_ptr<Operator> Optimizer::PushDownJoin(std::shared_ptr<Operator> plan) {
  for (auto &child : plan->children_) {
    child = PushDown(std::move(child));
  }
  auto join = std::dynamic_pointer_cast<NestedLoopJoinOperator>(plan);
  if (join && plan->children_.size() == 2 && join->join_condition_) {
    join->join_condition_ = RemapExpression(join->join_condition_, plan->children_[0]->OutputColumns(),
                                            &plan->children_[1]->OutputColumns());
  }
  return plan;
}

std::shared_ptr<Operator> Optimizer::PushDownSeqScan(std::shared_ptr<Operator> plan) { return plan; }

std::shared_ptr<Operator> Optimizer::ReorderJoin(std::shared_ptr<Operator> plan) {
  if (!plan) {
    return plan;
  }

  if (plan->GetType() == OperatorType::NESTEDLOOP) {
    std::vector<std::shared_ptr<Operator>> leaves;
    std::vector<std::shared_ptr<OperatorExpression>> join_predicates;
    FlattenJoinTree(plan, leaves, join_predicates);

    if (leaves.size() >= 3 && join_order_algorithm_ == JoinOrderAlgorithm::GREEDY) {
      std::vector<LeafInfo> leaf_infos(leaves.size());
      bool all_base_scans = true;
      std::unordered_map<std::string, size_t> alias_to_index;
      for (size_t i = 0; i < leaves.size(); ++i) {
        if (!GetLeafInfo(leaves[i], catalog_, leaf_infos[i])) {
          all_base_scans = false;
          break;
        }
        alias_to_index[leaf_infos[i].alias] = i;
      }

      std::vector<JoinEdge> edges;
      std::vector<std::shared_ptr<OperatorExpression>> residual_predicates;
      if (all_base_scans) {
        for (const auto &predicate : join_predicates) {
          // CROSS JOIN is represented by a constant TRUE condition. It is an
          // identity predicate, not a residual filter to preserve above the
          // reordered join tree.
          if (IsTrueConstant(predicate)) {
            continue;
          }
          JoinEdge edge;
          if (ExtractJoinEdge(predicate, edge) && alias_to_index.count(edge.left_table) &&
              alias_to_index.count(edge.right_table)) {
            edges.push_back(std::move(edge));
          } else {
            // Unsupported/non-equi join predicates must remain semantically
            // active after reordering. They are evaluated as a Filter above
            // the newly constructed join tree.
            residual_predicates.push_back(predicate);
          }
        }
      }

      if (all_base_scans && edges.size() >= leaves.size() - 1) {
        for (const auto &edge : edges) {
          ++leaf_infos[alias_to_index.at(edge.left_table)].degree;
          ++leaf_infos[alias_to_index.at(edge.right_table)].degree;
        }

        // Seed with the smallest relation; ties prefer a relation that joins to
        // more other relations, then preserve original FROM-clause order.
        size_t seed = 0;
        for (size_t i = 1; i < leaf_infos.size(); ++i) {
          if (leaf_infos[i].cardinality < leaf_infos[seed].cardinality ||
              (leaf_infos[i].cardinality == leaf_infos[seed].cardinality &&
               leaf_infos[i].degree > leaf_infos[seed].degree)) {
            seed = i;
          }
        }

        if (trace_enabled_) trace_ += "Greedy seed: " + leaf_infos[seed].alias +
            ", estimated rows=" + std::to_string(leaf_infos[seed].cardinality) + " (smallest relation; ties by join degree)\n";
        std::vector<bool> selected(leaves.size(), false);
        selected[seed] = true;
        std::unordered_set<std::string> selected_aliases{leaf_infos[seed].alias};
        std::shared_ptr<Operator> current = leaf_infos[seed].plan;
        double current_cardinality = leaf_infos[seed].cardinality;
        std::vector<bool> edge_used(edges.size(), false);
        bool connected = true;

        for (size_t step = 1; step < leaves.size(); ++step) {
          size_t best = leaves.size();
          double best_cost = std::numeric_limits<double>::infinity();
          for (size_t candidate = 0; candidate < leaves.size(); ++candidate) {
            if (selected[candidate]) {
              continue;
            }
            double divisor = 1.0;
            bool joins_selected = false;
            for (const auto &edge : edges) {
              if (edge.left_table == leaf_infos[candidate].alias && selected_aliases.count(edge.right_table)) {
                const auto &left_leaf = leaf_infos[alias_to_index.at(edge.left_table)];
                const auto &right_leaf = leaf_infos[alias_to_index.at(edge.right_table)];
                divisor = std::max(
                    divisor, static_cast<double>(std::max(GetDistinct(catalog_, left_leaf.table_name, edge.left_column),
                                                          GetDistinct(catalog_, right_leaf.table_name, edge.right_column))));
                joins_selected = true;
              } else if (edge.right_table == leaf_infos[candidate].alias && selected_aliases.count(edge.left_table)) {
                const auto &left_leaf = leaf_infos[alias_to_index.at(edge.left_table)];
                const auto &right_leaf = leaf_infos[alias_to_index.at(edge.right_table)];
                divisor = std::max(
                    divisor, static_cast<double>(std::max(GetDistinct(catalog_, left_leaf.table_name, edge.left_column),
                                                          GetDistinct(catalog_, right_leaf.table_name, edge.right_column))));
                joins_selected = true;
              }
            }
            if (!joins_selected) {
              continue;
            }
            const double cost = current_cardinality * leaf_infos[candidate].cardinality / divisor;
            if (trace_enabled_) trace_ += "Candidate: " + leaf_infos[candidate].alias +
                ", estimated output=" + std::to_string(cost) + " (current rows * candidate rows / max distinct)\n";
            if (cost < best_cost) {
              best_cost = cost;
              best = candidate;
            }
          }

          if (best == leaves.size()) {
            connected = false;
            break;
          }

          if (trace_enabled_) trace_ += "Selected: " + leaf_infos[best].alias +
              ", estimated output=" + std::to_string(best_cost) + "\n";
          std::vector<std::shared_ptr<OperatorExpression>> step_predicates;
          for (size_t i = 0; i < edges.size(); ++i) {
            if (edge_used[i]) {
              continue;
            }
            const auto &edge = edges[i];
            const bool connects =
                (edge.left_table == leaf_infos[best].alias && selected_aliases.count(edge.right_table)) ||
                (edge.right_table == leaf_infos[best].alias && selected_aliases.count(edge.left_table));
            if (connects) {
              step_predicates.push_back(edge.expression);
              edge_used[i] = true;
            }
          }
          if (step_predicates.empty()) {
            connected = false;
            break;
          }

          auto right_plan = leaf_infos[best].plan;
          auto join_condition = AndExpressions(step_predicates);
          join_condition = RemapExpression(join_condition, current->OutputColumns(), &right_plan->OutputColumns());
          ColumnList output_columns;
          AppendColumns(output_columns, current->OutputColumns());
          AppendColumns(output_columns, right_plan->OutputColumns());
          current = std::make_shared<NestedLoopJoinOperator>(std::make_shared<ColumnList>(output_columns), current,
                                                              right_plan, std::move(join_condition), JoinType::INNER);
          selected[best] = true;
          selected_aliases.insert(leaf_infos[best].alias);
          current_cardinality = std::max(1.0, best_cost);
        }

        if (connected) {
          if (!residual_predicates.empty()) {
            auto residual = AndExpressions(residual_predicates);
            residual = RemapExpression(residual, current->OutputColumns());
            current = std::make_shared<FilterOperator>(std::make_shared<ColumnList>(current->OutputColumns()), current,
                                                       std::move(residual));
          }
          return current;
        }
      }
    }

    for (auto &child : plan->children_) {
      child = ReorderJoin(std::move(child));
    }
    auto join = std::dynamic_pointer_cast<NestedLoopJoinOperator>(plan);
    if (join && plan->children_.size() == 2 && join->join_condition_) {
      join->join_condition_ = RemapExpression(join->join_condition_, plan->children_[0]->OutputColumns(),
                                              &plan->children_[1]->OutputColumns());
    }
    return plan;
  }

  for (auto &child : plan->children_) {
    child = ReorderJoin(std::move(child));
  }
  if (plan->GetType() == OperatorType::PROJECTION) {
    auto projection = std::dynamic_pointer_cast<ProjectionOperator>(plan);
    if (projection && !plan->children_.empty()) {
      for (auto &expr : projection->exprs_) {
        expr = RemapExpression(expr, plan->children_[0]->OutputColumns());
      }
    }
  } else if (plan->GetType() == OperatorType::FILTER) {
    auto filter = std::dynamic_pointer_cast<FilterOperator>(plan);
    if (filter && !plan->children_.empty()) {
      filter->predicate_ = RemapExpression(filter->predicate_, plan->children_[0]->OutputColumns());
    }
  } else if (plan->GetType() == OperatorType::ORDERBY) {
    auto order = std::dynamic_pointer_cast<OrderByOperator>(plan);
    if (order && !plan->children_.empty()) {
      for (auto &item : order->order_bys_) {
        item.second = RemapExpression(item.second, plan->children_[0]->OutputColumns());
      }
    }
  }
  return plan;
}

}  // namespace huadb
