#pragma once

// Function-pointer (fptr) extension: indirect-call resolution facet.
//
// Design: design/fptr-extension/02-design.md §4.2, decision D12 (accepted with
// owner amendments), backbone contract 06-backbone-contract.md (seam S8).
//
// M1 scope: reporting only.  The facet is *derived* from the pointer-use
// records the visitor already produced; it never changes history solving,
// categories or callbackMediation.  Later milestones (L1 slots, LIB, L2) add
// states/layers here without touching the visitor beyond their seams.
//
// Facts served (M1 claims): F01 F02 F25 F31 F38 F39 F40 F41.

#include "CastHistory/AnalysisState.h"
#include "CastHistory/HistoryMetrics.h"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/Expr.h>
#include <clang/AST/Stmt.h>
#include <clang/Analysis/CFG.h>
#include <clang/Analysis/Analyses/Dominators.h>
#include <clang/Basic/SourceManager.h>

#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/DenseSet.h>
#include <llvm/ADT/STLExtras.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/Support/JSON.h>

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace cast_history {

enum class IndirectResolutionState {
  None,            // the subject never reaches an indirect call
  Unresolved,
  ExternalUnknown, // reserved (M7)
  Signature,       // reserved (M9, L2)
  ExternalModeled, // reserved (M7)
  Set,
  Parametric,
  Exact,
};

enum class IndirectHistoryComposition { Full, Partial, None };

inline const char *indirectResolutionStateName(IndirectResolutionState s) {
  switch (s) {
  case IndirectResolutionState::None: return "none";
  case IndirectResolutionState::Unresolved: return "unresolved";
  case IndirectResolutionState::ExternalUnknown: return "external-unknown";
  case IndirectResolutionState::Signature: return "signature";
  case IndirectResolutionState::ExternalModeled: return "external-modeled";
  case IndirectResolutionState::Set: return "set";
  case IndirectResolutionState::Parametric: return "parametric";
  case IndirectResolutionState::Exact: return "exact";
  }
  return "unresolved";
}

// D12 (owner amendment): unresolved < external-unknown < signature <
// external-modeled < set < parametric = exact.
inline int indirectResolutionRank(IndirectResolutionState s) {
  switch (s) {
  case IndirectResolutionState::None: return 100; // never the weakest
  case IndirectResolutionState::Unresolved: return 0;
  case IndirectResolutionState::ExternalUnknown: return 1;
  case IndirectResolutionState::Signature: return 2;
  case IndirectResolutionState::ExternalModeled: return 3;
  case IndirectResolutionState::Set: return 4;
  case IndirectResolutionState::Parametric: return 5;
  case IndirectResolutionState::Exact: return 5;
  }
  return 0;
}

inline const char *indirectHistoryCompositionName(IndirectHistoryComposition c) {
  switch (c) {
  case IndirectHistoryComposition::Full: return "full";
  case IndirectHistoryComposition::Partial: return "partial";
  case IndirectHistoryComposition::None: return "none";
  }
  return "none";
}

// Layers ordered by how much precision was given up to reach the answer.
inline int fptrLayerRank(const std::string &layer) {
  if (layer == "L0") return 1;
  if (layer == "L1") return 2;
  if (layer == "LIB") return 3;
  if (layer == "L2") return 4;
  return 0; // "-"
}

// D8: per-target call-site guard evidence (deterministic sorted order by name).
struct IndirectCallTargetGuard {
  std::string name;
  bool guarded = false;
  bool sawUnguarded = false;
  std::set<std::string> guards;
};

struct IndirectCallSiteFacet {
  std::string callee;
  IndirectResolutionState state = IndirectResolutionState::Unresolved;
  std::string layer = "-";
  std::set<std::string> targets; // ordered by name: deterministic (D21)
  std::map<std::string, IndirectCallTargetGuard> targetGuards; // D8
  bool guarded = false;
  IndirectHistoryComposition composition = IndirectHistoryComposition::None;
  std::optional<bool> parametricClosed; // set iff state == Parametric
  bool signatureMismatch = false;
  // M2b (D29/D30): fn-type cast label and dispatch-correlation evidence.
  std::string ubKind = "none";
  std::string dispatchCorrelation = "unrelated";
  // D31: a call path may carry undef/null instead of a function.  These are
  // UB paths, not targets; `mode` is must when the element is unguarded.
  std::string undefKind = "none";
  std::string undefMode = "none";
  SourceSpan span;
};

struct IndirectCallResolutionFacet {
  IndirectResolutionState state = IndirectResolutionState::None;
  std::string layer = "-";
  bool signatureMismatch = false;
  std::string ubKind = "none";
  std::string dispatchCorrelation = "unrelated";
  std::string fixpoint = "quiescent";
  // D31: worst over the subject's sites (none < may < must) and the union of
  // element kinds.  Checker keys read these two fields.
  std::string indirectCallUndef = "none";
  std::string indirectCallUndefKind = "none";
  llvm::SmallVector<IndirectCallSiteFacet, 2> sites;
};

// D31 elements that reach an indirect call but are not function targets.  The
// visitor records them at seam S6 (keyed by the call span) and the facet reads
// them at S8; no cast-history state is changed.
struct FptrCallElements {
  bool hasParam = false;
  bool hasSlot = false;
  bool hasUndef = false;
  bool hasNull = false;
  bool hasTop = false;
  bool undefMust = false; // undef/null present on an unguarded element
  bool nullMust = false;
};
using FptrCallElementMap =
    std::map<std::tuple<std::string, unsigned, unsigned>, FptrCallElements>;

namespace detail_fptr {

inline bool contains(const std::string &s, const char *needle) {
  return s.find(needle) != std::string::npos;
}

// An indirect call reached by the subject: the call-argument record the
// visitor writes for `cb(x)` ("arg0 to <indirect>"), possibly reached through
// a direct call ("via run.$1; arg0 to <indirect>").
inline bool isIndirectCallAnchor(const PointerUseRecord &u) {
  return u.kind == PointerUseKind::CallArgument && u.span.line != 0 &&
         contains(u.detail, "to <indirect>");
}

// A record that carries evidence composed from a resolved indirect target.
inline bool isComposedTargetRecord(const PointerUseRecord &u) {
  const PointerUseProvenance &p = u.provenance;
  if (p.targetFunction.empty() && p.targetQualifiedName.empty())
    return false;
  if (contains(p.edgeKind, "function-pointer") || contains(p.source, "fnptr") ||
      contains(p.transferKind, "fnptr"))
    return true;
  const std::set<std::string> labels = pointerUseEvidenceSourceLabels(u);
  return labels.count("resolved-higher-order-pointer-use") ||
         labels.count("imported-function-pointer-pointer-use");
}

inline std::string targetName(const PointerUseProvenance &p) {
  return p.targetQualifiedName.empty() ? p.targetFunction
                                       : p.targetQualifiedName;
}

inline std::tuple<std::string, unsigned, unsigned> spanKey(const SourceSpan &s) {
  return {s.file, s.line, s.column};
}

inline std::string calleeTextFromDetail(const std::string &detail) {
  // "arg0 to <indirect>" -> "<indirect>"; "via run.$1; arg0 to <indirect>"
  // -> "run.$1 -> <indirect>".  The callee expression itself is not recorded
  // on the anchor today; M2's resolver (seam S6) records it.
  const std::string via = "via ";
  if (detail.rfind(via, 0) == 0) {
    size_t semi = detail.find(';');
    if (semi != std::string::npos)
      return detail.substr(via.size(), semi - via.size()) + " -> <indirect>";
  }
  return "<indirect>";
}

} // namespace detail_fptr

// M2b (D29): label fn-type casts by comparing the type at an indirect call
// with the type of the function reached through the cast chain.  Labels are
// keyed by call-site span, not by target name, so one incompatible site does
// not label every site that reaches the same function (review item 6).
inline int fptrUbKindRank(const std::string &kind) {
  if (kind == "signature-incompatible")
    return 2;
  if (kind == "param-type-incompatible")
    return 1;
  return 0;
}

inline std::string classifyFnTypeCast(clang::ASTContext &context,
                                      const clang::FunctionDecl *target,
                                      clang::QualType viaType,
                                      const clang::CallExpr *call) {
  if (!target || viaType.isNull())
    return "none";
  const auto *targetFnTy = target->getType()->getAs<clang::FunctionType>();
  const auto *viaFnTy =
      viaType->getPointeeType()->getAs<clang::FunctionType>();
  if (!targetFnTy || !viaFnTy)
    return "signature-incompatible";
  if (!context.hasSameUnqualifiedType(targetFnTy->getReturnType(),
                                      viaFnTy->getReturnType()))
    return "signature-incompatible";

  auto compareTypes = [&context](clang::QualType a, clang::QualType b,
                                 bool &paramOnly) -> bool {
    if (context.hasSameUnqualifiedType(a, b))
      return true;
    if (a->isPointerType() && b->isPointerType()) {
      paramOnly = true;
      return true;
    }
    return false;
  };

  const auto *targetProto =
      llvm::dyn_cast<clang::FunctionProtoType>(targetFnTy);
  const auto *viaProto = llvm::dyn_cast<clang::FunctionProtoType>(viaFnTy);

  if (targetProto && viaProto) {
    if (targetProto->getNumParams() != viaProto->getNumParams() ||
        targetProto->isVariadic() != viaProto->isVariadic())
      return "signature-incompatible";
    bool paramOnly = false;
    for (unsigned i = 0; i < targetProto->getNumParams(); ++i) {
      if (!compareTypes(targetProto->getParamType(i),
                        viaProto->getParamType(i), paramOnly))
        return "signature-incompatible";
    }
    return paramOnly ? "param-type-incompatible" : "none";
  }

  // F66 (C17 6.5.2.2p6): call through an unprototyped function-pointer type
  // (`int (*fp)()`).  Calling a variadic prototype without a prototype in
  // scope is UB; otherwise compare the default-promoted call arguments against
  // the target's parameter types.
  if (targetProto && !viaProto) {
    if (targetProto->isVariadic() || !call ||
        call->getNumArgs() != targetProto->getNumParams())
      return "signature-incompatible";
    bool paramOnly = false;
    for (unsigned i = 0; i < targetProto->getNumParams(); ++i) {
      const clang::Expr *arg = call->getArg(i);
      if (!arg)
        return "signature-incompatible";
      if (!compareTypes(targetProto->getParamType(i), arg->getType(),
                        paramOnly))
        return "signature-incompatible";
    }
    return paramOnly ? "param-type-incompatible" : "none";
  }

  // K&R unprototyped target (`int f(a) int a; {}` or `int f() {}`).
  const clang::FunctionDecl *def = target->getDefinition();
  const clang::FunctionDecl *paramSource = def ? def : target;
  const unsigned targetArity = paramSource->param_size();
  if (!def && targetArity == 0 && !target->hasPrototype())
    return "none";
  if (viaProto) {
    if (viaProto->isVariadic() || viaProto->getNumParams() != targetArity)
      return "signature-incompatible";
    bool paramOnly = false;
    for (unsigned i = 0; i < targetArity; ++i) {
      if (!compareTypes(paramSource->getParamDecl(i)->getType(),
                        viaProto->getParamType(i), paramOnly))
        return "signature-incompatible";
    }
    return paramOnly ? "param-type-incompatible" : "none";
  }
  if (!call || call->getNumArgs() != targetArity)
    return "signature-incompatible";
  bool paramOnly = false;
  for (unsigned i = 0; i < targetArity; ++i) {
    const clang::Expr *arg = call->getArg(i);
    if (!arg)
      return "signature-incompatible";
    if (!compareTypes(paramSource->getParamDecl(i)->getType(), arg->getType(),
                      paramOnly))
      return "signature-incompatible";
  }
  return paramOnly ? "param-type-incompatible" : "none";
}

inline std::map<std::tuple<std::string, unsigned, unsigned>, std::string>
fnTypeCastUbKinds(const clang::FunctionDecl *subject) {
  using SpanKey = std::tuple<std::string, unsigned, unsigned>;
  std::map<SpanKey, std::string> out;
  if (!subject || !subject->hasBody())
    return out;
  clang::ASTContext &context = subject->getASTContext();

  // Follow the last uniquely resolvable local assignment before the init.
  llvm::DenseMap<const clang::VarDecl *, const clang::Expr *> assignments;
  std::function<void(const clang::Stmt *)> collectAssignments =
      [&](const clang::Stmt *stmt) {
        if (!stmt)
          return;
        if (const auto *bo = llvm::dyn_cast<clang::BinaryOperator>(stmt)) {
          if (bo->getOpcode() == clang::BO_Assign) {
            const auto *dre = llvm::dyn_cast_or_null<clang::DeclRefExpr>(
                bo->getLHS()->IgnoreParenImpCasts());
            if (dre)
              if (const auto *vd =
                      llvm::dyn_cast<clang::VarDecl>(dre->getDecl()))
                assignments[vd] = bo->getRHS();
          }
        }
        for (const clang::Stmt *child : stmt->children())
          collectAssignments(child);
      };
  collectAssignments(subject->getBody());

  auto resolveTarget = [&assignments](const clang::Expr *expr,
                                      unsigned depth) -> const clang::FunctionDecl * {
    while (expr && depth++ < 8) {
      expr = expr->IgnoreParenImpCasts();
      if (const auto *uo = llvm::dyn_cast<clang::UnaryOperator>(expr)) {
        if (uo->getOpcode() != clang::UO_Deref &&
            uo->getOpcode() != clang::UO_AddrOf)
          return nullptr;
        expr = uo->getSubExpr();
        continue;
      }
      if (const auto *dre = llvm::dyn_cast<clang::DeclRefExpr>(expr)) {
        if (const auto *fd = llvm::dyn_cast<clang::FunctionDecl>(dre->getDecl()))
          return fd;
        if (const auto *vd = llvm::dyn_cast<clang::VarDecl>(dre->getDecl())) {
          const clang::Expr *rhs = assignments.lookup(vd);
          if (!rhs)
            rhs = vd->getInit();
          if (!rhs)
            return nullptr;
          expr = rhs;
          continue;
        }
        return nullptr;
      }
      if (const auto *ce = llvm::dyn_cast<clang::CastExpr>(expr)) {
        expr = ce->getSubExpr();
        continue;
      }
      return nullptr;
    }
    return nullptr;
  };

  clang::SourceManager &sm = context.getSourceManager();
  std::function<void(const clang::Stmt *)> walk = [&](const clang::Stmt *stmt) {
    if (!stmt)
      return;
    if (const auto *call = llvm::dyn_cast<clang::CallExpr>(stmt)) {
      if (!call->getDirectCallee()) {
        if (const clang::FunctionDecl *target =
                resolveTarget(call->getCallee(), 0)) {
          clang::QualType via =
              call->getCallee()->IgnoreParenImpCasts()->getType();
          if (via->isFunctionType())
            via = context.getPointerType(via);
          if (via->isFunctionPointerType()) {
            const std::string kind =
                classifyFnTypeCast(context, target, via, call);
            const clang::PresumedLoc loc =
                sm.getPresumedLoc(sm.getSpellingLoc(call->getExprLoc()));
            if (kind != "none" && loc.isValid()) {
              const SpanKey key{loc.getFilename() ? loc.getFilename() : "",
                                loc.getLine(), loc.getColumn()};
              std::string &prev = out[key];
              if (fptrUbKindRank(kind) > fptrUbKindRank(prev))
                prev = kind;
            }
          }
        }
      }
    }
    for (const clang::Stmt *child : stmt->children())
      walk(child);
  };
  walk(subject->getBody());
  return out;
}

// Build the facet for one subject from its pointer-use records.
//
// hasSymbolicCallbackRefs: the subject's own summary still contains a
//   higher-order reference ($k.$i), i.e. the callee is a formal parameter.
// enclosingCallbackFormalsClosed: whether every in-TU direct caller of the
//   subject's function resolves its function-pointer actuals (nullopt when
//   unknown); used for parametricClosure.
inline IndirectCallResolutionFacet buildIndirectCallResolutionFacet(
    const std::vector<PointerUseRecord> *uses, bool hasSymbolicCallbackRefs,
    std::optional<bool> enclosingCallbackFormalsClosed,
    const clang::FunctionDecl *subject = nullptr,
    llvm::StringRef fixpoint = "quiescent",
    const FptrCallElementMap &callElements = FptrCallElementMap()) {
  using namespace detail_fptr;
  IndirectCallResolutionFacet facet;
  facet.fixpoint = fixpoint.str();
  if (!uses)
    return facet;

  const std::map<std::tuple<std::string, unsigned, unsigned>, std::string>
      ubKinds = fnTypeCastUbKinds(subject);

  // Group anchors and composed records by call-site span.
  std::map<std::tuple<std::string, unsigned, unsigned>, IndirectCallSiteFacet>
      bySpan;
  for (const PointerUseRecord &u : *uses) {
    if (!isIndirectCallAnchor(u))
      continue;
    auto &site = bySpan[spanKey(u.span)];
    site.span = u.span;
    if (site.callee.empty() || site.callee == "<indirect>")
      site.callee = calleeTextFromDetail(u.detail);
  }
  for (const PointerUseRecord &u : *uses) {
    if (u.span.line == 0 || !isComposedTargetRecord(u))
      continue;
    auto it = bySpan.find(spanKey(u.span));
    if (it == bySpan.end())
      continue;
    const std::string name = targetName(u.provenance);
    if (!name.empty()) {
      it->second.targets.insert(name);
      IndirectCallTargetGuard &tg = it->second.targetGuards[name];
      tg.name = name;
      // D8: per-target call-site guard metadata.  Prefer the route guard
      // attached to the call transfer (`u.guard`); an unguarded route absorbs
      // any guarded witness for the same target.
      if (u.guard) {
        const std::string text = detail_metrics::trim(u.guard->text);
        if (!text.empty() && text != "always" && text != "<always>") {
          tg.guarded = true;
          tg.guards.insert(text);
        } else {
          tg.sawUnguarded = true;
        }
      } else {
        tg.sawUnguarded = true;
      }
    }
    if (callbackGuardLooksNontrivial(u))
      it->second.guarded = true;
  }
  for (auto &entry : bySpan) {
    for (auto &kv : entry.second.targetGuards) {
      if (kv.second.sawUnguarded) {
        kv.second.guarded = false;
        kv.second.guards.clear();
      }
    }
  }

  for (auto &entry : bySpan) {
    IndirectCallSiteFacet &site = entry.second;
    if (site.targets.size() == 1) {
      site.state = IndirectResolutionState::Exact;
      site.layer = "L0";
    } else if (site.targets.size() > 1) {
      site.state = IndirectResolutionState::Set;
      site.layer = "L0";
    } else if (hasSymbolicCallbackRefs) {
      site.state = IndirectResolutionState::Parametric;
      site.layer = "L0";
      site.parametricClosed = enclosingCallbackFormalsClosed.value_or(false);
    } else {
      site.state = IndirectResolutionState::Unresolved;
      site.layer = "-";
    }
    // M1: targets are only known through records that carry their evidence,
    // so a resolved site is fully composed.  "partial" appears once L1 slot
    // targets can be known without a transferred summary (M3).
    site.composition = site.targets.empty() ? IndirectHistoryComposition::None
                                            : IndirectHistoryComposition::Full;
    // D31: symbolic/UB elements reach the call through the CFG table.  They
    // are reporting evidence only; target sets above stay AST/CFG function
    // targets.  A residual Param makes the site parametric even when one arm
    // resolved to a concrete function (F57); a Slot is an L1 resolution.
    auto ceIt = callElements.find(spanKey(site.span));
    if (ceIt != callElements.end()) {
      const FptrCallElements &ce = ceIt->second;
      if (ce.hasParam) {
        site.state = IndirectResolutionState::Parametric;
        if (site.layer == "-")
          site.layer = "L0";
        site.parametricClosed = enclosingCallbackFormalsClosed.value_or(false);
      }
      if (ce.hasSlot)
        site.layer = "L1";
      if (ce.hasUndef && ce.hasNull) {
        site.undefKind = "null,undef";
      } else if (ce.hasNull) {
        site.undefKind = "null";
      } else if (ce.hasUndef) {
        site.undefKind = "undef";
      }
      bool must = (ce.hasUndef && ce.undefMust) || (ce.hasNull && ce.nullMust);
      if (site.undefKind != "none")
        site.undefMode = must ? "must" : "may";
      // D31: a lost-information element makes the site unresolved even when
      // another path resolved to a concrete target.  Partial targets are not
      // an exact/set answer (F61, unsupported RHS in a ternary arm).
      if (ce.hasTop) {
        site.state = IndirectResolutionState::Unresolved;
        site.layer = "-";
        site.parametricClosed.reset();
      }
    }
    const auto ub = ubKinds.find(spanKey(site.span));
    if (ub != ubKinds.end() && ub->second != "none") {
      site.signatureMismatch = true;
      site.ubKind = ub->second;
    }
    facet.sites.push_back(std::move(site));
  }

  if (facet.sites.empty())
    return facet;
  facet.state = facet.sites.front().state;
  int undefRank = 0;
  std::set<std::string> undefKinds;
  for (const IndirectCallSiteFacet &site : facet.sites) {
    const int r = indirectResolutionRank(site.state);
    const int cur = indirectResolutionRank(facet.state);
    if (r < cur || (r == cur && site.state == IndirectResolutionState::Parametric))
      facet.state = site.state; // weakest; parametric wins a tie with exact
    if (fptrLayerRank(site.layer) > fptrLayerRank(facet.layer))
      facet.layer = site.layer;
    facet.signatureMismatch = facet.signatureMismatch || site.signatureMismatch;
    if (site.ubKind != "none" &&
        (facet.ubKind == "none" || site.ubKind == "signature-incompatible"))
      facet.ubKind = site.ubKind;
    const int siteRank = site.undefMode == "must" ? 2
                         : site.undefMode == "may" ? 1
                                                   : 0;
    undefRank = std::max(undefRank, siteRank);
    if (site.undefKind.find("undef") != std::string::npos)
      undefKinds.insert("undef");
    if (site.undefKind.find("null") != std::string::npos)
      undefKinds.insert("null");
  }
  if (facet.signatureMismatch && facet.ubKind == "none")
    facet.ubKind = "signature-incompatible";
  facet.indirectCallUndef =
      undefRank == 2 ? "must" : undefRank == 1 ? "may" : "none";
  if (undefKinds.count("null") && undefKinds.count("undef"))
    facet.indirectCallUndefKind = "null,undef";
  else if (undefKinds.count("null"))
    facet.indirectCallUndefKind = "null";
  else if (undefKinds.count("undef"))
    facet.indirectCallUndefKind = "undef";
  return facet;
}

inline llvm::json::Value
indirectCallResolutionJson(const IndirectCallResolutionFacet &facet) {
  llvm::json::Array sites;
  for (const IndirectCallSiteFacet &site : facet.sites) {
    llvm::json::Array targets;
    llvm::json::Array targetGuards;
    for (const std::string &t : site.targets) {
      targets.push_back(t);
      llvm::json::Array guardsJson;
      bool targetGuarded = false;
      auto tgIt = site.targetGuards.find(t);
      if (tgIt != site.targetGuards.end()) {
        targetGuarded = tgIt->second.guarded;
        for (const std::string &g : tgIt->second.guards)
          guardsJson.push_back(g);
      }
      targetGuards.push_back(llvm::json::Object{
          {"name", t},
          {"guarded", targetGuarded},
          {"guards", std::move(guardsJson)}});
    }
    sites.push_back(llvm::json::Object{
        {"callee", site.callee},
        {"slot", nullptr},
        {"state", indirectResolutionStateName(site.state)},
        {"layer", site.layer},
        {"targets", std::move(targets)},
        {"targetGuards", std::move(targetGuards)},
        {"guarded", site.guarded},
        {"indirectHistoryComposition",
         indirectHistoryCompositionName(site.composition)},
        {"parametricClosure",
         site.parametricClosed
             ? llvm::json::Value(*site.parametricClosed ? "closed" : "open")
             : llvm::json::Value(nullptr)},
        {"signatureMismatch", site.signatureMismatch},
        {"ubKind", site.ubKind},
        {"dispatchCorrelation", site.dispatchCorrelation},
        {"undefKind", site.undefKind},
        {"undefMode", site.undefMode},
        {"span", llvm::json::Object{{"file", site.span.file},
                                    {"line", static_cast<int64_t>(site.span.line)},
                                    {"column",
                                     static_cast<int64_t>(site.span.column)}}}});
  }
  return llvm::json::Object{{"state", indirectResolutionStateName(facet.state)},
                            {"layer", facet.layer},
                            {"signatureMismatch", facet.signatureMismatch},
                            {"ubKind", facet.ubKind},
                            {"dispatchCorrelation", facet.dispatchCorrelation},
                            {"fixpoint", facet.fixpoint},
                             {"indirectCallUndef", facet.indirectCallUndef},
                             {"indirectCallUndefKind", facet.indirectCallUndefKind},
                            {"sites", std::move(sites)}};
}

// ---------------------------------------------------------------------------
// M2a — CFG-based function-pointer resolution (D24, D25; seams S1/S6).
//
// Facts served: F10 X12 F36 F44 F45 F46:run_while.
//
// The solver is a TU pre-pass: it builds one clang::CFG per function with a
// body and computes may-targets for each function-pointer carrier, with plain
// if/else edge labels and loop fixpoint over back edges.  It only returns a
// table of Expr* -> guarded target sets; it never touches cast-history state,
// categories or observation solving.  The visitor consults the table at seam
// S6 and falls back to its unchanged AST path when no entry exists (no usable
// CFG, or a capped solve).
// ---------------------------------------------------------------------------

// Must stay in sync with CastHistoryVisitor.h:25013 (S6 strips before lookup).
// A mismatch causes a lookup miss and the unchanged AST fallback, never a
// wrong target.
inline const clang::Expr *fptrStripFunctionValueCasts(const clang::Expr *expr) {
  const clang::Expr *current = expr;
  while (current) {
    current = current->IgnoreParens();
    if (const auto *ice = llvm::dyn_cast<clang::ImplicitCastExpr>(current)) {
      current = ice->getSubExpr();
      continue;
    }
    const auto *ce = llvm::dyn_cast<clang::CastExpr>(current);
    if (!ce || !ce->getSubExpr())
      break;
    const clang::Expr *semanticSubExpr = ce->getSubExpr()->IgnoreParenImpCasts();
    if (!semanticSubExpr ||
        (!ce->getType()->isFunctionType() &&
         !ce->getType()->isFunctionPointerType()))
      break;
    const clang::QualType subType = semanticSubExpr->getType();
    if (!subType->isFunctionType() && !subType->isFunctionPointerType())
      break;
    current = ce->getSubExpr();
  }
  return current ? current->IgnoreParenImpCasts() : nullptr;
}

// Must stay in sync with CastHistoryVisitor.h::peelCallableCallee.
// Strips parens, implicit casts, and function-designator dereferences so
// `(*cb)(x)` and `cb(x)` normalize to the same callee key.
inline const clang::Expr *fptrPeelCallable(const clang::Expr *expr) {
  if (!expr)
    return nullptr;
  expr = expr->IgnoreParenImpCasts();
  while (const auto *uo = llvm::dyn_cast<clang::UnaryOperator>(expr)) {
    if (uo->getOpcode() != clang::UO_Deref || !uo->getType()->isFunctionType())
      break;
    expr = uo->getSubExpr()->IgnoreParenImpCasts();
  }
  return expr;
}

// The solver stores syntax, not text.  Guard text is rendered by the visitor's
// own printer at S6 so it stays byte-identical with existing guard output.
struct FptrGuardEvidence {
  const clang::Expr *condition = nullptr; // CFG terminator condition
  bool polarity = true;                   // true: [c], false: [!(c)]
  // D31: a joined [] alternative (g and !g) is an absorbed, definite
  // unguarded fact.  It must stay unguarded on later CFG iterations; the
  // empty conjunction is only the unrefined entry guard and can be labelled.
  bool absorbed = false;
  // D31.c: the guard-alternative cap widened this path to `[*]` (some path,
  // guard unknown).  It is a may-guard, not the absorbing unconditional `[]`.
  bool unknown = false;
};

using FptrGuardConjunction = llvm::SmallVector<FptrGuardEvidence, 2>;

// D31 lattice elements.  Only Function is a call target; the others are
// reporting evidence or lost information at seam S6/S8.
enum class FptrElementKind {
  Function,
  Param,
  Slot,
  Undef,
  Null,
  Top,
};

struct FptrCFGTarget {
  const clang::FunctionDecl *decl = nullptr; // Function elements only
  const clang::ValueDecl *slotDecl = nullptr; // Slot(key) elements only
  FptrElementKind kind = FptrElementKind::Function;
  std::string qualifiedName; // D21: stable sort key / symbolic name
  std::string reason;        // Top(reason) from D31
  llvm::SmallVector<FptrGuardConjunction, 4> guardAlternatives; // OR of ANDs
  bool viaBackEdge = false;
  // Guard growth past the cap widens to `[*]` (may, guard unknown) instead of
  // dropping an alternative.  It is not the absorbing unconditional `[]`.
  bool guardUnknown = false;
  // C2: Slot elements refined by a non-null check (`if (g)`, `g != NULL`,
  // `if (!g) return;`) suppress re-injecting `slotHasNull` at recordCall.
  bool nonNullRefined = false;
};

struct FptrCFGEntry {
  llvm::SmallVector<FptrCFGTarget, 4> targets; // sorted by D21 key
  bool approximated = false;
  bool capped = false;
  // r2 review F5: a Top or Param element also reaches the call, so `targets`
  // is a partial set.  S6 must not specialize on it.
  bool incomplete = false;
};

class FptrCFGTable {
public:
  void record(const clang::Expr *raw, const clang::Expr *stripped,
              FptrCFGEntry entry) {
    llvm::SmallVector<const clang::Expr *, 2> keys{raw, stripped};
    for (const clang::Expr *key : keys) {
      if (!key)
        continue;
      // The visitor strips before lookup, so the stripped key wins when the
      // raw and stripped expressions differ.  Never overwrite a richer entry.
      auto it = entries.find(key);
      if (it == entries.end()) {
        entries[key] = entry;
        continue;
      }
      const bool incomplete = it->second.incomplete || entry.incomplete;
      if (entry.targets.size() > it->second.targets.size())
        it->second = entry;
      it->second.incomplete = incomplete; // never lose partiality
    }
  }

  const FptrCFGEntry *lookup(const clang::Expr *expr) const {
    if (!expr)
      return nullptr;
    auto it = entries.find(expr);
    return it == entries.end() ? nullptr : &it->second;
  }

  bool empty() const { return entries.empty(); }
  // TU-wide reason for the opt-in S1 diagnostic.
  llvm::StringRef terminationReason() const {
    return capped ? llvm::StringRef("capped") : llvm::StringRef("quiescent");
  }
  // S8 reports per-subject evidence: a cap in one function must not mark an
  // unrelated function's facet as capped (review item 7).
  llvm::StringRef terminationReason(const clang::FunctionDecl *fd) const {
    return fd && cappedFunctions.count(canonicalFunctionKey(fd))
               ? llvm::StringRef("capped")
               : llvm::StringRef("quiescent");
  }
  void markCapped(const clang::FunctionDecl *fd = nullptr) {
    capped = true;
    if (fd)
      cappedFunctions.insert(canonicalFunctionKey(fd));
  }
  void markApproximated(const clang::FunctionDecl *fd) {
    if (fd)
      approximatedFunctions.insert(canonicalFunctionKey(fd));
  }
  bool isApproximated(const clang::FunctionDecl *fd) const {
    return fd && approximatedFunctions.count(canonicalFunctionKey(fd)) != 0;
  }

  // D31 Slot(key) resolution: the TU-wide set of functions assigned to a
  // global/static carrier, plus whether static zero-init contributes null.
  //
  // Keys are canonical VarDecls (r2 review F4): redeclarations of one global
  // share a single solution.  `hasTop` marks a slot whose TU-wide writes are
  // not fully known (extern without a definition here, address taken, or an
  // RHS that is not a function/null designator).
  void setSlotSolution(const clang::ValueDecl *slot,
                       llvm::SmallVector<const clang::FunctionDecl *, 4> functions,
                       bool hasNull, bool hasTop = false) {
    slot = slotKey(slot);
    slotFunctions[slot] = std::move(functions);
    if (hasNull)
      slotNull.insert(slot);
    if (hasTop)
      slotTop.insert(slot);
  }
  llvm::ArrayRef<const clang::FunctionDecl *>
  slotFunctionsFor(const clang::ValueDecl *slot) const {
    auto it = slotFunctions.find(slotKey(slot));
    return it == slotFunctions.end() ? llvm::ArrayRef<const clang::FunctionDecl *>()
                                     : llvm::ArrayRef<const clang::FunctionDecl *>(it->second);
  }
  bool slotHasNull(const clang::ValueDecl *slot) const {
    return slot && slotNull.count(slotKey(slot)) != 0;
  }
  bool slotHasTop(const clang::ValueDecl *slot) const {
    return slot && slotTop.count(slotKey(slot)) != 0;
  }
  static const clang::ValueDecl *slotKey(const clang::ValueDecl *slot) {
    if (const auto *var = llvm::dyn_cast_or_null<clang::VarDecl>(slot))
      return var->getCanonicalDecl();
    return slot;
  }

  // D31: non-function elements that reach each indirect call, keyed by the
  // call span so S8 can report UB paths without changing cast-history state.
  const FptrCallElementMap &callElementMap() const { return callElements; }
  void recordCallElements(
      const std::tuple<std::string, unsigned, unsigned> &key,
      const FptrCallElements &elements) {
    FptrCallElements &dst = callElements[key];
    dst.hasParam = dst.hasParam || elements.hasParam;
    dst.hasSlot = dst.hasSlot || elements.hasSlot;
    dst.hasUndef = dst.hasUndef || elements.hasUndef;
    dst.hasNull = dst.hasNull || elements.hasNull;
    dst.hasTop = dst.hasTop || elements.hasTop;
    dst.undefMust = dst.undefMust || elements.undefMust;
    dst.nullMust = dst.nullMust || elements.nullMust;
  }

private:
  // Review r2 item 6: prototypes and definitions are different FunctionDecl
  // nodes.  Store and query solver facts against the definition when one is
  // available, so a cap recorded while solving the body is visible to S8 even
  // when the subject is reached through a forward declaration.
  static const clang::FunctionDecl *
  canonicalFunctionKey(const clang::FunctionDecl *fd) {
    if (!fd)
      return nullptr;
    if (const clang::FunctionDecl *definition = fd->getDefinition())
      return definition;
    return fd->getCanonicalDecl();
  }

  llvm::DenseMap<const clang::Expr *, FptrCFGEntry> entries;
  llvm::DenseMap<const clang::ValueDecl *,
                 llvm::SmallVector<const clang::FunctionDecl *, 4>>
      slotFunctions;
  llvm::DenseSet<const clang::ValueDecl *> slotNull;
  llvm::DenseSet<const clang::ValueDecl *> slotTop;
  FptrCallElementMap callElements;
  llvm::DenseSet<const clang::FunctionDecl *> approximatedFunctions;
  llvm::DenseSet<const clang::FunctionDecl *> cappedFunctions;
  bool capped = false;
};

class FptrCFGSolver {
public:
  // Default target-set capacity.  This is deliberately separate from the
  // guard-alternative cap: the two dimensions protect different things, and a
  // target overflow must never silently drop a reachable function.
  static constexpr unsigned DefaultMaxTargets = 64;

  // Default guard-alternative capacity.  D31.c measures this on bench after
  // the relevance rule; until that data is available 64 is a conservative
  // choice (the same order as the target cap, well above the 8-alternative
  // examples) and overflow widens to `[*]` instead of dropping a path.
  static constexpr unsigned DefaultMaxGuardAlternatives = 64;

  explicit FptrCFGSolver(clang::ASTContext &context,
                         unsigned maxTargets = DefaultMaxTargets,
                         unsigned maxGuardAlternatives =
                             DefaultMaxGuardAlternatives)
      : context(context),
        maxTargets(maxTargets ? maxTargets : DefaultMaxTargets),
        maxGuardAlternatives(maxGuardAlternatives
                                 ? maxGuardAlternatives
                                 : DefaultMaxGuardAlternatives) {}

  FptrCFGTable solve() {
    FptrCFGTable table;
    prepareTU(table);
    clang::TranslationUnitDecl *tu = context.getTranslationUnitDecl();
    for (const clang::Decl *decl : tu->decls())
      solveFunction(decl, table);
    return table;
  }

private:
  using CarrierSet = llvm::DenseSet<const clang::ValueDecl *>;

  struct FptrGlobalWrite {
    const clang::ValueDecl *carrier = nullptr;
    llvm::SmallVector<const clang::FunctionDecl *, 4> functions;
    bool hasNull = false;
    bool hasTop = false; // an RHS that is not a function/null designator
  };

  static bool isFnPtrCarrierType(clang::QualType type) {
    if (type.isNull())
      return false;
    type = type.getCanonicalType();
    if (type->isFunctionPointerType())
      return true;
    if (const auto *ptr = type->getAs<clang::PointerType>())
      return isFnPtrCarrierType(ptr->getPointeeType());
    if (const auto *array = type->getAsArrayTypeUnsafe())
      return isFnPtrCarrierType(array->getElementType());
    return false;
  }

  static const clang::ValueDecl *
  carrierDeclFromExpr(const clang::Expr *expr) {
    if (!expr)
      return nullptr;
    const auto *dre = llvm::dyn_cast<clang::DeclRefExpr>(
        expr->IgnoreParenImpCasts());
    if (!dre)
      return nullptr;
    const auto *vd = llvm::dyn_cast<clang::ValueDecl>(dre->getDecl());
    return vd && isFnPtrCarrierType(vd->getType()) ? canonicalCarrier(vd)
                                                    : nullptr;
  }

  // r2 review F4: every carrier key is canonical, so `extern T g;` and the
  // later definition `T g = f;` are the same slot.  Locals and parameters are
  // their own canonical decl.
  // `NULL`, `(void *)0`, and also `(handler_t)0`, which is a null pointer
  // value although C does not call it a null pointer constant.
  bool isNullConstant(const clang::Expr *expr) const {
    if (!expr || expr->isValueDependent())
      return false;
    if (expr->isNullPointerConstant(context,
                                    clang::Expr::NPC_ValueDependentIsNotNull) !=
        clang::Expr::NPCK_NotNull)
      return true;
    if (!expr->getType()->isPointerType())
      return false;
    const auto *il =
        llvm::dyn_cast<clang::IntegerLiteral>(expr->IgnoreParenCasts());
    return il && il->getValue().isZero();
  }

  static const clang::ValueDecl *canonicalCarrier(const clang::ValueDecl *vd) {
    return FptrCFGTable::slotKey(vd);
  }

  static void collectCarriersFromExpr(const clang::Expr *expr,
                                      CarrierSet &out) {
    if (!expr)
      return;
    if (const auto *ove = llvm::dyn_cast<clang::OpaqueValueExpr>(expr)) {
      collectCarriersFromExpr(ove->getSourceExpr(), out);
      return;
    }
    if (const clang::ValueDecl *vd = carrierDeclFromExpr(expr))
      out.insert(vd);
    for (const clang::Stmt *child : expr->children())
      if (const auto *childExpr = llvm::dyn_cast<clang::Expr>(child))
        collectCarriersFromExpr(childExpr, out);
  }

  static void collectWritesFromStmt(const clang::Stmt *stmt, CarrierSet &out) {
    if (!stmt)
      return;
    if (const auto *ds = llvm::dyn_cast<clang::DeclStmt>(stmt)) {
      for (const clang::Decl *d : ds->decls())
        if (const auto *vd = llvm::dyn_cast<clang::VarDecl>(d))
          if (vd->getInit() && isFnPtrCarrierType(vd->getType()))
            out.insert(vd);
    }
    if (const auto *bo = llvm::dyn_cast<clang::BinaryOperator>(stmt)) {
      if (bo->getOpcode() == clang::BO_Assign)
        if (const clang::ValueDecl *vd = carrierDeclFromExpr(bo->getLHS()))
          out.insert(vd);
    }
    for (const clang::Stmt *child : stmt->children())
      collectWritesFromStmt(child, out);
  }

  // Collects the function/null designators of a slot RHS or initializer.
  // Returns false when some part is not a designator (a copy from another
  // carrier, a call, a load, ...): the caller must then add Top for the slot
  // instead of trusting the partial set (r2 review F1).
  bool collectRhsFunctions(const clang::Expr *expr,
                           llvm::SmallVector<const clang::FunctionDecl *, 4>
                               &functions,
                           bool &hasNull) const {
    if (!expr)
      return false;
    if (isNullConstant(expr)) { // `NULL`, `(handler_t)0`, `(void *)0`
      hasNull = true;
      return true;
    }
    if (const auto *ile =
            llvm::dyn_cast<clang::InitListExpr>(expr->IgnoreParenImpCasts())) {
      bool decomposed = true;
      for (const clang::Expr *init : ile->inits())
        decomposed &= collectRhsFunctions(init, functions, hasNull);
      if (ile->getNumInits() == 0 || ile->hasArrayFiller())
        hasNull = true; // `{0}`-style and implicit trailing zero-init
      return decomposed;
    }
    if (llvm::isa<clang::ImplicitValueInitExpr>(expr->IgnoreParenImpCasts())) {
      hasNull = true;
      return true;
    }
    const clang::Expr *e = fptrStripFunctionValueCasts(expr);
    if (!e)
      return false;
    if (const auto *co = llvm::dyn_cast<clang::ConditionalOperator>(e)) {
      bool lhs = collectRhsFunctions(co->getTrueExpr(), functions, hasNull);
      bool rhs = collectRhsFunctions(co->getFalseExpr(), functions, hasNull);
      return lhs && rhs;
    }
    if (const auto *co = llvm::dyn_cast<clang::BinaryConditionalOperator>(e)) {
      bool lhs = collectRhsFunctions(co->getCommon(), functions, hasNull);
      bool rhs = collectRhsFunctions(co->getFalseExpr(), functions, hasNull);
      return lhs && rhs;
    }
    if (const auto *il = llvm::dyn_cast<clang::IntegerLiteral>(e)) {
      if (il->getValue().isZero()) {
        hasNull = true;
        return true;
      }
      return false;
    }
    if (llvm::isa<clang::CXXNullPtrLiteralExpr>(e)) {
      hasNull = true;
      return true;
    }
    if (const auto *uo = llvm::dyn_cast<clang::UnaryOperator>(e)) {
      if (uo->getOpcode() == clang::UO_AddrOf)
        e = uo->getSubExpr()->IgnoreParenImpCasts();
    }
    if (const auto *dre = llvm::dyn_cast<clang::DeclRefExpr>(e))
      if (const auto *fd = llvm::dyn_cast<clang::FunctionDecl>(dre->getDecl())) {
        if (!llvm::is_contained(functions, fd))
          functions.push_back(fd);
        return true;
      }
    return false;
  }

  struct FptrPathState {
    // Empty for an unvisited block.  The entry block is seeded with a single
    // empty conjunction below; every other block only receives conjunctions
    // from real predecessors.  Seeding every default state here would inject
    // a spurious unguarded alternative at every join.
    llvm::SmallVector<FptrGuardConjunction, 4> pathGuards;
    llvm::DenseMap<const clang::ValueDecl *,
                   llvm::SmallVector<FptrCFGTarget, 4>>
        values;
  };

  clang::ASTContext &context;
  unsigned maxTargets;
  unsigned maxGuardAlternatives;
  // Set when a guard-alternative set had to be widened to `[*]` in the
  // current function.  It is reset per function and only marks the function
  // approximated; unlike a target/cap overflow it does not invalidate the
  // CFG entry.
  bool guardOverflow = false;

  // D31: TU-wide facts used at S1.  They are collected before solving so that
  // the transfer functions stay local to one CFG element.
  llvm::DenseMap<const clang::ValueDecl *, bool> globalFptrVars;
  llvm::DenseMap<const clang::FunctionDecl *,
                 llvm::SmallVector<FptrGlobalWrite, 4>>
      functionFptrWrites;
  llvm::DenseMap<const clang::FunctionDecl *, CarrierSet>
      escapedLocalsByFunction;
  // r2 review F2: functions whose transitive effect on globals is unknown
  // (an indirect call, or a direct call to a function with no body in this
  // TU).  Every other defined function's `functionFptrWrites` entry is closed
  // over its callees.
  llvm::DenseSet<const clang::FunctionDecl *> opaqueFunctions;
  // r2 review F6: globals whose address is taken.  Writes through the
  // pointer are not modelled, so they are Top after any call or indirect
  // store.
  CarrierSet addressTakenSlots;
  // Globals a function writes on every path that returns: a top-level
  // statement of its body with no earlier return/goto.  Only these allow a
  // strong update at a call; every other summarized write is weak.
  llvm::DenseMap<const clang::FunctionDecl *, CarrierSet> mustWriteSlots;

  // A clang builtin (printf, memcpy, __builtin_expect, ...) cannot name a
  // TU global; it can reach a carrier only through a pointer or callback
  // argument, so it is opaque only when it receives one.
  static bool isCarrierFreeBuiltinCall(const clang::CallExpr *call) {
    const clang::FunctionDecl *direct = call->getDirectCallee();
    if (!direct || direct->getBuiltinID() == 0)
      return false;
    for (const clang::Expr *arg : call->arguments()) {
      if (!arg)
        continue;
      if (isFnPtrCarrierType(arg->getType()))
        return false;
      clang::QualType t = arg->IgnoreParenImpCasts()->getType();
      if (const auto *ptr = t->getAs<clang::PointerType>())
        if (ptr->getPointeeType()->isVoidType() ||
            isFnPtrCarrierType(ptr->getPointeeType()))
          return false; // `memcpy(&h, ...)`, `memset(&g, ...)`
    }
    return true;
  }

  static bool containsEarlyExit(const clang::Stmt *stmt) {
    if (!stmt)
      return false;
    if (llvm::isa<clang::ReturnStmt>(stmt) || llvm::isa<clang::GotoStmt>(stmt) ||
        llvm::isa<clang::IndirectGotoStmt>(stmt))
      return true;
    for (const clang::Stmt *child : stmt->children())
      if (containsEarlyExit(child))
        return true;
    return false;
  }

  // M2b: syntax-only labels for switch/ternary CFG edges.  Cached by AST node
  // so repeated transfers reuse the same Expr* and guard dedup stays stable.
  llvm::DenseSet<const clang::Expr *> ternaryConditions;
  llvm::DenseMap<const clang::Stmt *, const clang::Expr *> caseCondition;
  // A GNU case range needs both bounds in the cache key; keying by LHS alone
  // would make `case 2 ... 4` and `case 2` share the wrong guard.
  llvm::DenseMap<std::pair<const clang::Expr *, const clang::Expr *>,
                 const clang::Expr *>
      caseGuard;
  llvm::DenseMap<const clang::Stmt *, const clang::Expr *> defaultGuard;

  const clang::Expr *makeBinary(const clang::Expr *lhs, const clang::Expr *rhs,
                                clang::BinaryOperator::Opcode op) {
    return clang::BinaryOperator::Create(
        context, const_cast<clang::Expr *>(lhs), const_cast<clang::Expr *>(rhs),
        op, context.IntTy, clang::VK_PRValue, clang::OK_Ordinary,
        clang::SourceLocation(), clang::FPOptionsOverride());
  }

  const clang::Expr *guardForCase(const clang::Expr *cond,
                                  const clang::Expr *value,
                                  const clang::Expr *upper = nullptr) {
    const clang::Expr *lower = value->IgnoreParenImpCasts();
    const clang::Expr *hi = upper ? upper->IgnoreParenImpCasts() : nullptr;
    const std::pair<const clang::Expr *, const clang::Expr *> key{lower, hi};
    auto it = caseGuard.find(key);
    if (it != caseGuard.end())
      return it->second;
    const clang::Expr *label = makeBinary(cond, lower, clang::BO_EQ);
    if (hi) {
      label = makeBinary(makeBinary(cond, lower, clang::BO_GE),
                         makeBinary(cond, hi, clang::BO_LE), clang::BO_LAnd);
    }
    caseGuard[key] = label;
    return label;
  }

  // Returns nullptr when the switch has no case labels: a default-only switch
  // is unconditional, not `!(cond)` (review item 4).
  const clang::Expr *guardForDefault(const clang::Expr *cond,
                                     const clang::SwitchStmt *sw) {
    auto it = defaultGuard.find(sw);
    if (it != defaultGuard.end())
      return it->second;
    const clang::Expr *disjunction = nullptr;
    for (const clang::SwitchCase *sc = sw->getSwitchCaseList(); sc;
         sc = sc->getNextSwitchCase()) {
      if (const auto *cs = llvm::dyn_cast<clang::CaseStmt>(sc)) {
        const clang::Expr *label =
            guardForCase(cond, cs->getLHS(), cs->getRHS());
        disjunction = disjunction ? makeBinary(disjunction, label, clang::BO_LOr)
                                  : label;
      }
    }
    defaultGuard[sw] = disjunction;
    return disjunction;
  }

  void collectControlLabels(const clang::Stmt *stmt) {
    if (!stmt)
      return;
    if (const auto *co = llvm::dyn_cast<clang::ConditionalOperator>(stmt)) {
      if (co->getCond())
        ternaryConditions.insert(co->getCond()->IgnoreParenImpCasts());
    } else if (const auto *co =
                   llvm::dyn_cast<clang::BinaryConditionalOperator>(stmt)) {
      if (co->getCond())
        ternaryConditions.insert(co->getCond()->IgnoreParenImpCasts());
    } else if (const auto *sw = llvm::dyn_cast<clang::SwitchStmt>(stmt)) {
      if (const auto *cond = llvm::dyn_cast_or_null<clang::Expr>(sw->getCond())) {
        const clang::Expr *key = cond->IgnoreParenImpCasts();
        for (const clang::SwitchCase *sc = sw->getSwitchCaseList(); sc;
             sc = sc->getNextSwitchCase()) {
          if (const auto *cs = llvm::dyn_cast<clang::CaseStmt>(sc)) {
            caseCondition[cs] = key;
            guardForCase(key, cs->getLHS(), cs->getRHS());
          }
        }
        const clang::Expr *otherwise = guardForDefault(key, sw);
        for (const clang::SwitchCase *sc = sw->getSwitchCaseList(); sc;
             sc = sc->getNextSwitchCase())
          if (llvm::isa<clang::DefaultStmt>(sc))
            defaultGuard[sc] = otherwise;
      }
    }
    for (const clang::Stmt *child : stmt->children())
      collectControlLabels(child);
  }

  static std::string qualifiedNameOf(const clang::FunctionDecl *fd) {
    std::string name = fd ? fd->getQualifiedNameAsString() : std::string();
    return name.empty() ? std::string("<anonymous>") : name;
  }

  static std::string qualifiedNameOf(const clang::ValueDecl *vd) {
    std::string name = vd ? vd->getQualifiedNameAsString() : std::string();
    return name.empty() ? std::string("<anonymous>") : name;
  }

  static bool isAbsorbed(const FptrGuardEvidence &evidence) {
    return evidence.absorbed;
  }

  static bool isAbsorbedConjunction(const FptrGuardConjunction &conjunction) {
    return conjunction.size() == 1 && isAbsorbed(conjunction.front());
  }

  static FptrGuardConjunction absorbedConjunction() {
    return FptrGuardConjunction{FptrGuardEvidence{nullptr, true, true}};
  }

  static bool isUnknown(const FptrGuardEvidence &evidence) {
    return evidence.unknown;
  }

  static bool isUnknownConjunction(const FptrGuardConjunction &conjunction) {
    return conjunction.size() == 1 && isUnknown(conjunction.front());
  }

  static FptrGuardConjunction unknownConjunction() {
    // D31.c `[*]`: some path, guard unknown.  Not absorbed, not `[]`.
    return FptrGuardConjunction{FptrGuardEvidence{nullptr, true, false, true}};
  }

  static bool sameEvidence(const FptrGuardEvidence &a,
                           const FptrGuardEvidence &b) {
    if (a.absorbed || b.absorbed)
      return a.absorbed == b.absorbed;
    if (a.unknown || b.unknown)
      return a.unknown == b.unknown;
    return a.condition == b.condition && a.polarity == b.polarity;
  }

  static bool sameConjunction(const FptrGuardConjunction &a,
                              const FptrGuardConjunction &b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), sameEvidence);
  }

  static void canonicalize(FptrGuardConjunction &conjunction) {
    llvm::sort(conjunction, [](const FptrGuardEvidence &a,
                               const FptrGuardEvidence &b) {
      if (a.absorbed != b.absorbed)
        return !a.absorbed && b.absorbed;
      if (a.unknown != b.unknown)
        return !a.unknown && b.unknown;
      if (a.condition != b.condition)
        return std::less<const clang::Expr *>()(a.condition, b.condition);
      return a.polarity < b.polarity;
    });
    conjunction.erase(std::unique(conjunction.begin(), conjunction.end(),
                                  sameEvidence),
                      conjunction.end());
  }

  // [X ∧ g] ∨ [X ∧ !(g)] -> [X].  Canonical order makes the comparison cheap
  // and keeps guard text stable across join orders.
  static bool isComplementPair(const FptrGuardConjunction &a,
                               const FptrGuardConjunction &b) {
    if (a.size() != b.size() || a.empty() || isAbsorbedConjunction(a) ||
        isAbsorbedConjunction(b) || isUnknownConjunction(a) ||
        isUnknownConjunction(b))
      return false;
    size_t differing = 0;
    for (size_t i = 0; i < a.size(); ++i) {
      if (sameEvidence(a[i], b[i]))
        continue;
      if (a[i].condition != b[i].condition || a[i].polarity == b[i].polarity)
        return false;
      if (++differing > 1)
        return false;
    }
    return differing == 1;
  }

  static FptrGuardConjunction withoutDifferingAtom(
      const FptrGuardConjunction &a, const FptrGuardConjunction &b) {
    FptrGuardConjunction out;
    for (size_t i = 0; i < a.size(); ++i)
      if (sameEvidence(a[i], b[i]))
        out.push_back(a[i]);
    return out;
  }

  static bool sameGuardList(
      const llvm::SmallVector<FptrGuardConjunction, 4> &a,
      const llvm::SmallVector<FptrGuardConjunction, 4> &b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), sameConjunction);
  }

  static void addUniqueConjunction(
      llvm::SmallVector<FptrGuardConjunction, 4> &list,
      FptrGuardConjunction conjunction) {
    canonicalize(conjunction);
    if (!llvm::any_of(list, [&](const FptrGuardConjunction &c) {
          return sameConjunction(c, conjunction);
        }))
      list.push_back(std::move(conjunction));
  }

  // D31: a pure union of two guard-alternative sets.  Keeping this functional
  // makes the CFG worklist idempotent; an in-place merge can oscillate between
  // [] and [g] when both edges of a branch revisit the same join.
  llvm::SmallVector<FptrGuardConjunction, 4>
  mergeGuardLists(const llvm::SmallVector<FptrGuardConjunction, 4> &a,
                  const llvm::SmallVector<FptrGuardConjunction, 4> &b) {
    if (a.empty())
      return b;
    if (b.empty())
      return a;

    llvm::SmallVector<FptrGuardConjunction, 4> work;
    bool sawUnguarded = false;
    bool sawAbsorbed = false;
    const llvm::SmallVector<FptrGuardConjunction, 4> *lists[2] = {&a, &b};
    for (const llvm::SmallVector<FptrGuardConjunction, 4> *list : lists) {
      for (const FptrGuardConjunction &conjunction : *list) {
        if (conjunction.empty()) {
          sawUnguarded = true;
          continue;
        }
        if (isAbsorbedConjunction(conjunction)) {
          sawAbsorbed = true;
          continue;
        }
        addUniqueConjunction(work, conjunction);
      }
    }

    // D1/D4: unguarded `[]` is the lattice top (reachable on all paths) and is
    // idempotent under `[] v X -> []` at loop heads while remaining labelable
    // by later edges inside a loop body or after a complement join.
    if (sawAbsorbed || sawUnguarded || work.empty())
      return llvm::SmallVector<FptrGuardConjunction, 4>{
          FptrGuardConjunction()};

    // [X ∧ g] ∨ [X ∧ !(g)] -> [X].  The collapse is exact: every path holds
    // the same guarded target, so the surviving conjunction is the shared
    // condition X.  mergeTargets only merges guards for the same target decl,
    // so different targets never meet here.  An empty collapse is the
    // unrefined entry [] -- labelable by later edges -- not the absorbing
    // sentinel.  Bound the passes so a malformed guard set cannot spin; the
    // target cap still widens the target set separately.
    const unsigned passes = std::max(1u, 2u * static_cast<unsigned>(work.size()));
    for (unsigned pass = 0; pass < passes; ++pass) {
      bool changed = false;
      for (size_t i = 0; i < work.size() && !changed; ++i) {
        for (size_t j = i + 1; j < work.size(); ++j) {
          if (!isComplementPair(work[i], work[j]))
            continue;
          FptrGuardConjunction merged =
              withoutDifferingAtom(work[i], work[j]);
          work.erase(work.begin() + j);
          work.erase(work.begin() + i);
          if (merged.empty())
            return llvm::SmallVector<FptrGuardConjunction, 4>{
                FptrGuardConjunction()};
          addUniqueConjunction(work, std::move(merged));
          changed = true;
          break;
        }
      }
      if (!changed)
        break;
    }
    // D31.c: never truncate silently.  A widened `[*]` means "some path,
    // guard unknown": it counts as may, is not the absorbing `[]`, and makes
    // the function approximated without discarding its CFG entry.
    if (work.size() > maxGuardAlternatives) {
      guardOverflow = true;
      return llvm::SmallVector<FptrGuardConjunction, 4>{unknownConjunction()};
    }
    return work;
  }

  static llvm::SmallVector<FptrGuardConjunction, 4>
  withEvidence(llvm::SmallVector<FptrGuardConjunction, 4> conjunctions,
               const FptrGuardEvidence &evidence) {
    llvm::SmallVector<FptrGuardConjunction, 4> out;
    for (FptrGuardConjunction &conjunction : conjunctions) {
      // D31: an absorbed [] stays unguarded on later iterations.  The
      // unrefined entry [] is different: the first branch labels it.
      if (isAbsorbedConjunction(conjunction)) {
        addUniqueConjunction(out, absorbedConjunction());
        continue;
      }
      // A widened `[*]` already says the guard is unknown.  Adding the next
      // branch's atom to it would invent correlation evidence.
      if (llvm::any_of(conjunction, isUnknown)) {
        addUniqueConjunction(out, conjunction);
        continue;
      }
      if (conjunction.empty()) {
        addUniqueConjunction(out, FptrGuardConjunction{evidence});
        continue;
      }
      // A switch case edge and its immediate fallthrough carry the same case
      // label; keep one copy so guard text stays minimal and stable.
      if (llvm::any_of(conjunction, [&evidence](const FptrGuardEvidence &e) {
            return sameEvidence(e, evidence);
          })) {
        addUniqueConjunction(out, conjunction);
        continue;
      }
      conjunction.push_back(evidence);
      addUniqueConjunction(out, std::move(conjunction));
    }
    if (out.empty())
      out.push_back(FptrGuardConjunction{evidence});
    return out;
  }

  static bool sameElement(const FptrCFGTarget &a, const FptrCFGTarget &b) {
    return a.kind == b.kind && a.decl == b.decl && a.slotDecl == b.slotDecl &&
           a.qualifiedName == b.qualifiedName && a.reason == b.reason;
  }

  bool mergeTargets(llvm::SmallVector<FptrCFGTarget, 4> &dst,
                    const llvm::SmallVector<FptrCFGTarget, 4> &src,
                    unsigned maxTargets, bool &overflow) {
    bool changed = false;
    for (const FptrCFGTarget &candidate : src) {
      FptrCFGTarget *existing = nullptr;
      for (FptrCFGTarget &target : dst)
        if (sameElement(target, candidate)) {
          existing = &target;
          break;
        }
      const bool candidateUnknown =
          llvm::any_of(candidate.guardAlternatives, isUnknownConjunction);
      if (!existing) {
        if (dst.size() >= maxTargets) {
          overflow = true;
          continue;
        }
        FptrCFGTarget added = candidate;
        added.guardUnknown = added.guardUnknown || candidateUnknown;
        dst.push_back(std::move(added));
        changed = true;
        continue;
      }
      llvm::SmallVector<FptrGuardConjunction, 4> mergedGuards =
          mergeGuardLists(existing->guardAlternatives,
                          candidate.guardAlternatives);
      if (!sameGuardList(existing->guardAlternatives, mergedGuards)) {
        existing->guardAlternatives = mergedGuards;
        changed = true;
      }
      // Recompute from the current guards: a later absorbed `[]` or
      // complement merge can remove the widened path.  A sticky flag would
      // keep reporting `[*]` after the guard is known again.
      // r2 review F8: no trailing sticky OR of the candidate flag, which
      // undid this recompute and kept re-enqueueing joins.
      const bool mergedUnknown =
          llvm::any_of(mergedGuards, isUnknownConjunction);
      if (existing->guardUnknown != mergedUnknown) {
        existing->guardUnknown = mergedUnknown;
        changed = true;
      }
      if (candidate.viaBackEdge && !existing->viaBackEdge) {
        existing->viaBackEdge = true;
        changed = true;
      }
      // C2: a Slot stays non-null refined only when every merged path proved
      // it non-null; monotone (true -> false at most once per slot per block).
      const bool mergedNonNull =
          existing->nonNullRefined && candidate.nonNullRefined;
      if (existing->nonNullRefined != mergedNonNull) {
        existing->nonNullRefined = mergedNonNull;
        changed = true;
      }
    }
    return changed;
  }

  bool mergeState(FptrPathState &dst, const FptrPathState &src,
                  unsigned maxTargets, bool &overflow) {
    bool changed = false;
    llvm::SmallVector<FptrGuardConjunction, 4> mergedPathGuards =
        mergeGuardLists(dst.pathGuards, src.pathGuards);
    if (!sameGuardList(dst.pathGuards, mergedPathGuards)) {
      dst.pathGuards = std::move(mergedPathGuards);
      changed = true;
    }
    for (const auto &kv : src.values) {
      llvm::SmallVector<FptrCFGTarget, 4> &targets = dst.values[kv.first];
      changed |= mergeTargets(targets, kv.second, maxTargets, overflow);
    }
    return changed;
  }

  // Collect all ternary condition keys reachable through a (possibly cast or
  // nested) conditional expression.
  static void collectTernaryConditions(
      const clang::Expr *expr,
      llvm::SmallVectorImpl<const clang::Expr *> &out) {
    const clang::Expr *e = expr ? fptrStripFunctionValueCasts(expr) : nullptr;
    if (const auto *co = llvm::dyn_cast_or_null<clang::ConditionalOperator>(e)) {
      if (co->getCond())
        out.push_back(co->getCond()->IgnoreParenImpCasts());
      collectTernaryConditions(co->getTrueExpr(), out);
      collectTernaryConditions(co->getFalseExpr(), out);
    } else if (const auto *bco =
                   llvm::dyn_cast_or_null<clang::BinaryConditionalOperator>(e)) {
      if (bco->getCond())
        out.push_back(bco->getCond()->IgnoreParenImpCasts());
      collectTernaryConditions(bco->getCommon(), out);
      collectTernaryConditions(bco->getFalseExpr(), out);
    }
  }

  static const clang::Expr *peelCallable(const clang::Expr *expr) {
    return fptrPeelCallable(expr);
  }

  // B1: MemberExpr and ArraySubscriptExpr callees are unmodeled storage forms
  // until M3b/M3c models those slots.  Skip emitting CFG entries and
  // Top("unsupported-rhs") call-element flags for them so Seam S6 and Seam S8
  // fall through cleanly to existing AST L0 functionPointerFieldTargetSets.
  static bool isUnmodeledStorageCallee(const clang::Expr *peeledCallee) {
    if (!peeledCallee)
      return false;
    const clang::Expr *base = fptrStripFunctionValueCasts(peeledCallee);
    if (!base)
      base = peeledCallee;
    base = peelCallable(base);
    return base && (llvm::isa<clang::MemberExpr>(base) ||
                    llvm::isa<clang::ArraySubscriptExpr>(base));
  }

  static FptrCFGTarget makeElement(
      FptrElementKind kind, llvm::StringRef name, llvm::StringRef reason,
      const llvm::SmallVector<FptrGuardConjunction, 4> &guards) {
    FptrCFGTarget element;
    element.kind = kind;
    element.qualifiedName = name.str();
    element.reason = reason.str();
    element.guardAlternatives = guards;
    return element;
  }

  static FptrCFGTarget topElement(
      llvm::StringRef reason,
      const llvm::SmallVector<FptrGuardConjunction, 4> &guards) {
    return makeElement(FptrElementKind::Top, reason, reason, guards);
  }

  // D7 / C1 / D2 / D3: conjoin two guard lists (cross product, canonicalize,
  // dedupe, widen to [*] past maxGuardAlternatives).  The empty conjunction is
  // the identity and absorbed normalizes to it.  When dropContradictions is
  // true (same-point composition, non-back-edge), an alternative naming both
  // polarities of one condition is unsatisfiable and dropped.
  static bool isContradictoryConjunction(const FptrGuardConjunction &c) {
    for (size_t i = 0; i < c.size(); ++i) {
      if (c[i].absorbed || c[i].unknown)
        continue;
      for (size_t j = i + 1; j < c.size(); ++j) {
        if (c[j].absorbed || c[j].unknown)
          continue;
        if (c[i].condition == c[j].condition &&
            c[i].polarity != c[j].polarity)
          return true;
      }
    }
    return false;
  }

  llvm::SmallVector<FptrGuardConjunction, 4>
  conjoinGuardLists(const llvm::SmallVector<FptrGuardConjunction, 4> &a,
                    const llvm::SmallVector<FptrGuardConjunction, 4> &b,
                    bool dropContradictions = true) {
    if (a.empty())
      return b;
    if (b.empty())
      return a;
    llvm::SmallVector<FptrGuardConjunction, 4> out;
    bool sawUnknown = false;
    for (const FptrGuardConjunction &leftRaw : a) {
      if (isUnknownConjunction(leftRaw)) {
        sawUnknown = true;
        continue;
      }
      FptrGuardConjunction left =
          isAbsorbedConjunction(leftRaw) ? FptrGuardConjunction() : leftRaw;
      for (const FptrGuardConjunction &rightRaw : b) {
        if (isUnknownConjunction(rightRaw)) {
          sawUnknown = true;
          continue;
        }
        FptrGuardConjunction merged = left;
        if (!isAbsorbedConjunction(rightRaw))
          merged.append(rightRaw.begin(), rightRaw.end());
        canonicalize(merged);
        if (dropContradictions && isContradictoryConjunction(merged))
          continue;
        addUniqueConjunction(out, std::move(merged));
      }
    }
    if (sawUnknown)
      return llvm::SmallVector<FptrGuardConjunction, 4>{unknownConjunction()};
    if (out.size() > maxGuardAlternatives) {
      guardOverflow = true;
      return llvm::SmallVector<FptrGuardConjunction, 4>{unknownConjunction()};
    }
    return out;
  }

  llvm::SmallVector<FptrCFGTarget, 4>
  targetsOf(const clang::Expr *expr, FptrPathState &state,
            bool copySite = false, bool *targetOverflowOut = nullptr) {
    llvm::SmallVector<FptrCFGTarget, 4> out;
    if (isNullConstant(expr)) {
      out.push_back(
          makeElement(FptrElementKind::Null, "null", "", state.pathGuards));
      return out;
    }
    const clang::Expr *e = fptrStripFunctionValueCasts(expr);
    if (!e) {
      // D31: an unsupported RHS is lost information for this carrier only.
      out.push_back(topElement("unsupported-rhs", state.pathGuards));
      return out;
    }
    // D31: the zero value is a defined null element, not an empty target set.
    if (const auto *il = llvm::dyn_cast<clang::IntegerLiteral>(e)) {
      if (il->getValue().isZero()) {
        out.push_back(
            makeElement(FptrElementKind::Null, "null", "", state.pathGuards));
        return out;
      }
    }
    if (llvm::isa<clang::CXXNullPtrLiteralExpr>(e)) {
      out.push_back(
          makeElement(FptrElementKind::Null, "null", "", state.pathGuards));
      return out;
    }

    // B2/B7 (C1, D2, D3, D5): compose ternary arm guards structurally as
    // armElementGuards ∧ {cond, polarity} ∧ preTernaryPathGuards, preserving
    // nested ternary and copied-carrier guards and merging matching targets.
    auto applyTernaryArm = [&](llvm::SmallVector<FptrCFGTarget, 4> arms,
                               const clang::Expr *cond, bool polarity) {
      llvm::SmallVector<FptrGuardConjunction, 4> armGuard;
      if (cond)
        armGuard.push_back(
            FptrGuardConjunction{FptrGuardEvidence{cond, polarity}});
      llvm::SmallVector<FptrGuardConjunction, 4> combinedArm =
          armGuard.empty() ? state.pathGuards
                           : conjoinGuardLists(state.pathGuards, armGuard);
      if (combinedArm.empty())
        return;
      bool localOverflow = false;
      bool &overflowRef =
          targetOverflowOut ? *targetOverflowOut : localOverflow;
      for (FptrCFGTarget &target : arms) {
        if (target.guardAlternatives.empty())
          target.guardAlternatives = combinedArm;
        else
          target.guardAlternatives = conjoinGuardLists(
              target.guardAlternatives, combinedArm, !target.viaBackEdge);
        if (target.guardAlternatives.empty())
          continue;
        llvm::SmallVector<FptrCFGTarget, 4> single;
        single.push_back(std::move(target));
        mergeTargets(out, single, maxTargets, overflowRef);
      }
    };
    if (const auto *co = llvm::dyn_cast<clang::ConditionalOperator>(e)) {
      const clang::Expr *cond =
          co->getCond() ? co->getCond()->IgnoreParenImpCasts() : nullptr;
      applyTernaryArm(
          targetsOf(co->getTrueExpr(), state, copySite, targetOverflowOut),
          cond, true);
      applyTernaryArm(
          targetsOf(co->getFalseExpr(), state, copySite, targetOverflowOut),
          cond, false);
      return out;
    }
    if (const auto *co = llvm::dyn_cast<clang::BinaryConditionalOperator>(e)) {
      const clang::Expr *cond =
          co->getCond() ? co->getCond()->IgnoreParenImpCasts() : nullptr;
      applyTernaryArm(
          targetsOf(co->getCommon(), state, copySite, targetOverflowOut), cond,
          true);
      applyTernaryArm(
          targetsOf(co->getFalseExpr(), state, copySite, targetOverflowOut),
          cond, false);
      return out;
    }

    // `&f` is a fully resolved function designator; other address-of/deref
    // forms (pointer-to-pointer, fields, subscripts, call returns) are marked
    // incomplete so S6 falls back instead of trusting a partial set.
    if (const auto *uo = llvm::dyn_cast<clang::UnaryOperator>(e)) {
      if (uo->getOpcode() == clang::UO_AddrOf) {
        const auto *dre = llvm::dyn_cast_or_null<clang::DeclRefExpr>(
            uo->getSubExpr()->IgnoreParenImpCasts());
        if (dre)
          if (const auto *fd =
                  llvm::dyn_cast<clang::FunctionDecl>(dre->getDecl())) {
            FptrCFGTarget target;
            target.decl = fd;
            target.qualifiedName = qualifiedNameOf(fd);
            target.guardAlternatives = state.pathGuards;
            out.push_back(std::move(target));
            return out;
          }
      }
      out.push_back(topElement("unsupported-rhs", state.pathGuards));
      return out;
    }

    const auto *dre = llvm::dyn_cast<clang::DeclRefExpr>(e);
    if (!dre) {
      out.push_back(topElement("unsupported-rhs", state.pathGuards));
      return out;
    }
    if (const auto *fd = llvm::dyn_cast<clang::FunctionDecl>(dre->getDecl())) {
      FptrCFGTarget target;
      target.decl = fd;
      target.qualifiedName = qualifiedNameOf(fd);
      target.guardAlternatives = state.pathGuards;
      out.push_back(std::move(target));
      return out;
    }
    if (const auto *vd = llvm::dyn_cast<clang::ValueDecl>(dre->getDecl())) {
      auto it = state.values.find(canonicalCarrier(vd));
      if (it != state.values.end()) {
        if (!copySite)
          return it->second;
        // The source carrier may be defined outside this control region, so
        // applyEdge never relabelled it (D7).  The copy inherits the value
        // under the copy-site path condition.
        llvm::SmallVector<FptrCFGTarget, 4> copied;
        for (const FptrCFGTarget &srcTarget : it->second) {
          FptrCFGTarget target = srcTarget;
          target.guardAlternatives = conjoinGuardLists(
              target.guardAlternatives, state.pathGuards, !target.viaBackEdge);
          if (!target.guardAlternatives.empty())
            copied.push_back(std::move(target));
        }
        return copied;
      }
    }
    out.push_back(topElement("unsupported-rhs", state.pathGuards));
    return out;
  }

  static const clang::Expr *unwrapConditionExpr(const clang::Expr *expr) {
    while (expr) {
      expr = expr->IgnoreParenImpCasts();
      if (const auto *ove = llvm::dyn_cast<clang::OpaqueValueExpr>(expr)) {
        expr = ove->getSourceExpr();
        continue;
      }
      break;
    }
    return expr;
  }

  // B4 (C2/C13): recognize `cb`, `!cb`, `cb != NULL/0`, and `cb == NULL/0`
  // (with either operand order and arbitrary outer `!` negations).  Returns
  // `{canonicalCarrier, isNonNull}` for this edge.
  std::optional<std::pair<const clang::ValueDecl *, bool>>
  extractNullTest(const clang::Expr *cond, bool edgePolarity) const {
    const clang::Expr *e = unwrapConditionExpr(cond);
    bool isNonNull = edgePolarity;
    while (const auto *uo = llvm::dyn_cast_or_null<clang::UnaryOperator>(e)) {
      if (uo->getOpcode() != clang::UO_LNot)
        break;
      isNonNull = !isNonNull;
      e = unwrapConditionExpr(uo->getSubExpr());
    }
    if (!e)
      return std::nullopt;
    if (const clang::ValueDecl *vd = carrierDeclFromExpr(e))
      return std::make_pair(vd, isNonNull);
    if (const auto *bo = llvm::dyn_cast<clang::BinaryOperator>(e)) {
      if (bo->getOpcode() == clang::BO_NE || bo->getOpcode() == clang::BO_EQ) {
        const clang::Expr *lhs = bo->getLHS();
        const clang::Expr *rhs = bo->getRHS();
        const clang::ValueDecl *vd = nullptr;
        if (isNullConstant(rhs))
          vd = carrierDeclFromExpr(unwrapConditionExpr(lhs));
        else if (isNullConstant(lhs))
          vd = carrierDeclFromExpr(unwrapConditionExpr(rhs));
        if (vd) {
          // `cb != 0` true => non-null; `cb == 0` true => null.
          if (bo->getOpcode() == clang::BO_EQ)
            isNonNull = !isNonNull;
          return std::make_pair(vd, isNonNull);
        }
      }
    }
    return std::nullopt;
  }

  // M2c: recursively decompose guaranteed boolean conjuncts (`A && B` when true,
  // `A || B` when false via De Morgan, unwrapping outer `!`) so null and
  // equality refinement work across compound short-circuit conditions.
  static void collectActiveBooleanAtoms(
      const clang::Expr *expr, bool polarity,
      llvm::SmallVectorImpl<std::pair<const clang::Expr *, bool>> &out,
      unsigned depth = 0) {
    if (!expr || depth > 16)
      return;
    const clang::Expr *e = unwrapConditionExpr(expr);
    while (const auto *uo = llvm::dyn_cast_or_null<clang::UnaryOperator>(e)) {
      if (uo->getOpcode() != clang::UO_LNot)
        break;
      polarity = !polarity;
      e = unwrapConditionExpr(uo->getSubExpr());
    }
    if (!e)
      return;
    if (const auto *bo = llvm::dyn_cast<clang::BinaryOperator>(e)) {
      if ((bo->getOpcode() == clang::BO_LAnd && polarity) ||
          (bo->getOpcode() == clang::BO_LOr && !polarity)) {
        collectActiveBooleanAtoms(bo->getLHS(), polarity, out, depth + 1);
        collectActiveBooleanAtoms(bo->getRHS(), polarity, out, depth + 1);
        return;
      }
    }
    out.push_back({e, polarity});
  }

  void applyEdge(FptrPathState &state,
                 const std::optional<FptrGuardEvidence> &evidence,
                 const CarrierSet &relevant,
                 bool pathGuardOnly = false) const {
    if (!evidence)
      return;
    if (relevant.empty()) {
      // r2 review F9 / D5: a ternary used directly as a callee has no carrier,
      // but its arms and enclosing ifs still need the edge label on pathGuards.
      if (pathGuardOnly)
        state.pathGuards = withEvidence(std::move(state.pathGuards), *evidence);
      return;
    }
    state.pathGuards = withEvidence(std::move(state.pathGuards), *evidence);
    for (auto &kv : state.values) {
      if (!relevant.count(kv.first))
        continue;
      for (FptrCFGTarget &target : kv.second)
        target.guardAlternatives =
            withEvidence(std::move(target.guardAlternatives), *evidence);
    }

    llvm::SmallVector<std::pair<const clang::Expr *, bool>, 4> activeAtoms;
    collectActiveBooleanAtoms(evidence->condition, evidence->polarity,
                              activeAtoms);

    // D31(a) / B4 (C2, C13) / M2c: null-test refinement on `cb`, `!cb`,
    // `cb != NULL/0`, `cb == NULL/0`, including guaranteed conjuncts of
    // compound `&&`/`||` conditions.  True (non-null) removes Null and marks
    // Slot elements nonNullRefined; false (null) keeps only Null/Undef and
    // synthesizes Null for Param/Slot/Top carriers.  Never refines Undef.
    for (const auto &atom : activeAtoms) {
      if (auto nullTest = extractNullTest(atom.first, atom.second)) {
        const clang::ValueDecl *testedCarrier = nullTest->first;
        const bool isNonNull = nullTest->second;
        if (testedCarrier && relevant.count(testedCarrier)) {
          auto it = state.values.find(testedCarrier);
          if (it != state.values.end()) {
            if (isNonNull) {
              it->second.erase(
                  llvm::remove_if(it->second,
                                  [](const FptrCFGTarget &target) {
                                    return target.kind == FptrElementKind::Null;
                                  }),
                  it->second.end());
              for (FptrCFGTarget &target : it->second)
                if (target.kind == FptrElementKind::Slot)
                  target.nonNullRefined = true;
            } else {
              const bool hasNull = llvm::any_of(
                  it->second, [](const FptrCFGTarget &target) {
                    return target.kind == FptrElementKind::Null;
                  });
              const bool hasSymbolicOrTop = llvm::any_of(
                  it->second, [](const FptrCFGTarget &target) {
                    return target.kind == FptrElementKind::Param ||
                           target.kind == FptrElementKind::Slot ||
                           target.kind == FptrElementKind::Top;
                  });
              if (hasNull || hasSymbolicOrTop) {
                it->second.erase(
                    llvm::remove_if(it->second,
                                    [](const FptrCFGTarget &target) {
                                      return target.kind != FptrElementKind::Null &&
                                             target.kind != FptrElementKind::Undef;
                                    }),
                    it->second.end());
                if (!hasNull)
                  it->second.push_back(makeElement(FptrElementKind::Null, "null",
                                                   "", state.pathGuards));
              }
            }
          }
        }
      }
    }

    // F29 / B6 / M2c: equality refinement on `cb == f` / `f == cb` (true edge)
    // or `cb != f` (false edge), accepting `&f`, canonicalizing the carrier,
    // preserving any incoming Undef element, and checking compound conjuncts.
    auto functionSide = [](const clang::Expr *e) -> const clang::FunctionDecl * {
      e = fptrStripFunctionValueCasts(e);
      if (!e)
        return nullptr;
      if (const auto *uo = llvm::dyn_cast<clang::UnaryOperator>(e)) {
        if (uo->getOpcode() == clang::UO_AddrOf)
          e = uo->getSubExpr()->IgnoreParenImpCasts();
      }
      const auto *dre = llvm::dyn_cast_or_null<clang::DeclRefExpr>(e);
      return dre ? llvm::dyn_cast<clang::FunctionDecl>(dre->getDecl())
                 : nullptr;
    };
    for (const auto &atom : activeAtoms) {
      const auto *bo = llvm::dyn_cast_or_null<clang::BinaryOperator>(atom.first);
      if (!bo)
        continue;
      const bool eqPolarity = atom.second;
      const bool narrowsToFunction =
          (bo->getOpcode() == clang::BO_EQ && eqPolarity) ||
          (bo->getOpcode() == clang::BO_NE && !eqPolarity);
      if (!narrowsToFunction)
        continue;
      const clang::Expr *lhs = bo->getLHS()->IgnoreParenImpCasts();
      const clang::Expr *rhs = bo->getRHS()->IgnoreParenImpCasts();
      const clang::FunctionDecl *fn = functionSide(lhs);
      const clang::ValueDecl *carrier = carrierDeclFromExpr(rhs);
      if (!fn) {
        fn = functionSide(rhs);
        carrier = carrierDeclFromExpr(lhs);
      }
      if (!fn || !carrier)
        continue;
      carrier = canonicalCarrier(carrier);
      llvm::SmallVector<FptrCFGTarget, 4> preservedUndef;
      auto curIt = state.values.find(carrier);
      if (curIt != state.values.end()) {
        for (const FptrCFGTarget &existing : curIt->second)
          if (existing.kind == FptrElementKind::Undef)
            preservedUndef.push_back(existing);
      }
      FptrCFGTarget narrowed;
      narrowed.decl = fn;
      narrowed.qualifiedName = qualifiedNameOf(fn);
      narrowed.guardAlternatives = state.pathGuards;
      state.values[carrier].clear();
      for (FptrCFGTarget &u : preservedUndef)
        state.values[carrier].push_back(std::move(u));
      state.values[carrier].push_back(std::move(narrowed));
    }
  }

  // M2c: in clang::CFG, short-circuit `&&`/`||` chains split into one block per
  // operand; a downstream `BO_LAnd`/`BO_LOr` or `IfStmt` terminator carries the
  // full compound expression even though the current block only evaluated its
  // rightmost operand.  Walk down logical RHS leaves to get the exact atom
  // tested at this block (stopping at unary `!` or non-logical expressions).
  static const clang::Expr *
  shortCircuitLeafCondition(const clang::Expr *expr) {
    const clang::Expr *e = unwrapConditionExpr(expr);
    while (const auto *bo = llvm::dyn_cast_or_null<clang::BinaryOperator>(e)) {
      if (!bo->isLogicalOp())
        break;
      e = unwrapConditionExpr(bo->getRHS());
    }
    return e;
  }

  std::optional<FptrGuardEvidence>
  edgeEvidence(const clang::CFGBlock *pred, const clang::CFGBlock *succ) {
    const clang::Stmt *terminator = pred->getTerminator().getStmt();
    unsigned index = 0;
    bool found = false;
    for (auto it = pred->succ_begin(); it != pred->succ_end(); ++it, ++index) {
      if (it->getReachableBlock() == succ) {
        found = true;
        break;
      }
    }
    if (!found)
      return std::nullopt;
    // D31 item 3: switch successors are identified by their CFG label, not
    // by their position.  A three-arm switch has successors at indices 0, 1
    // and 2; rejecting the last one would leave that arm unguarded.  The
    // index restriction remains for IfStmt and ternary terminators, where
    // successor 0/1 is the true/false polarity.
    const bool switchEdge = terminator && llvm::isa<clang::SwitchStmt>(terminator);
    if (index > 1 && !switchEdge)
      return std::nullopt;
    if (terminator && llvm::isa<clang::IfStmt>(terminator)) {
      const clang::Expr *condition = shortCircuitLeafCondition(
          llvm::dyn_cast_or_null<clang::Expr>(pred->getTerminatorCondition()));
      return condition ? std::optional<FptrGuardEvidence>(
                             FptrGuardEvidence{condition, index == 0})
                       : std::nullopt;
    }
    // M2c: short-circuit `&&` / `||` terminators label their LHS true (succ 0)
    // and false (succ 1) edges so RHS calls/assignments inherit the exact LHS
    // guard and null/equality refinement.
    if (const auto *bo =
            llvm::dyn_cast_or_null<clang::BinaryOperator>(terminator)) {
      if (bo->isLogicalOp()) {
        const clang::Expr *lhs = shortCircuitLeafCondition(bo->getLHS());
        return lhs ? std::optional<FptrGuardEvidence>(
                         FptrGuardEvidence{lhs, index == 0})
                   : std::nullopt;
      }
    }
    if (terminator && llvm::isa<clang::SwitchStmt>(terminator)) {
      const auto *cond = llvm::dyn_cast_or_null<clang::Expr>(
          pred->getTerminatorCondition());
      if (!cond)
        return std::nullopt;
      cond = cond->IgnoreParenImpCasts();
      if (const clang::Stmt *label = succ->getLabel()) {
        if (const auto *cs = llvm::dyn_cast<clang::CaseStmt>(label))
          return FptrGuardEvidence{
              guardForCase(cond, cs->getLHS(), cs->getRHS()), true};
        if (llvm::isa<clang::DefaultStmt>(label)) {
          auto dg = defaultGuard.find(label);
          if (dg == defaultGuard.end() || !dg->second)
            return std::nullopt; // default-only switch: no guard
          return FptrGuardEvidence{dg->second, false};
        }
      }
      return std::nullopt;
    }
    // Fallthrough into the next case inherits the preceding label's guard.
    if (const clang::Stmt *label = pred->getLabel()) {
      auto cc = caseCondition.find(label);
      if (cc != caseCondition.end()) {
        const auto *cs = llvm::cast<clang::CaseStmt>(label);
        return FptrGuardEvidence{
            guardForCase(cc->second, cs->getLHS(), cs->getRHS()), true};
      }
      if (llvm::isa<clang::DefaultStmt>(label)) {
        auto dg = defaultGuard.find(label);
        if (dg != defaultGuard.end() && dg->second)
          return FptrGuardEvidence{dg->second, false};
      }
    }
    // Ternary condition block: true arm is successor 0, false arm successor 1.
    // clang records the whole ?: expression as the terminator, so use the
    // terminator condition (or the operator's own condition) as the label.
    const clang::Expr *termCond =
        llvm::dyn_cast_or_null<clang::Expr>(pred->getTerminatorCondition());
    if (!termCond) {
      if (const auto *co =
              llvm::dyn_cast_or_null<clang::ConditionalOperator>(terminator))
        termCond = co->getCond();
      else if (const auto *co =
                   llvm::dyn_cast_or_null<clang::BinaryConditionalOperator>(
                       terminator))
        termCond = co->getCond();
    }
    if (termCond) {
      const clang::Expr *key = termCond->IgnoreParenImpCasts();
      if (ternaryConditions.count(key))
        return FptrGuardEvidence{key, index == 0};
    }
    return std::nullopt; // loops and plain edges stay raw (M2a behavior)
  }

  // M2c: goto (including indirect goto), short-circuit `&&`/`||`, and combined
  // loop/switch/ternary control flow are now solved directly on clang::CFG.
  static bool hasUnsupportedControlFlow(const clang::Stmt * /*stmt*/) {
    return false;
  }

  static void findBackEdges(
      const clang::CFGBlock *block,
      llvm::DenseMap<const clang::CFGBlock *, unsigned> &color,
      std::set<std::pair<const clang::CFGBlock *, const clang::CFGBlock *>>
          &backEdges) {
    color[block] = 1;
    for (auto it = block->succ_begin(); it != block->succ_end(); ++it) {
      const clang::CFGBlock *succ = it->getReachableBlock();
      if (!succ)
        continue;
      unsigned succColor = color.lookup(succ);
      if (succColor == 1)
        backEdges.insert({block, succ});
      else if (succColor == 0)
        findBackEdges(succ, color, backEdges);
    }
    color[block] = 2;
  }

  static void buildPostOrder(
      const clang::CFGBlock *block,
      llvm::DenseSet<const clang::CFGBlock *> &seen,
      std::vector<const clang::CFGBlock *> &postOrder) {
    if (!seen.insert(block).second)
      return;
    for (auto it = block->succ_begin(); it != block->succ_end(); ++it) {
      const clang::CFGBlock *succ = it->getReachableBlock();
      if (succ)
        buildPostOrder(succ, seen, postOrder);
    }
    postOrder.push_back(block);
  }

  // D31 Slot(key) facts for the TU.  Residual risk (documented in
  // m2.review/rc1.2.4-work/04-validation.md): a global with external linkage
  // that is *defined* here is treated as TU-closed, so writes from other TUs
  // are not seen.  An extern declaration without a definition here is Top.
  void prepareTU(FptrCFGTable &table) {
    clang::TranslationUnitDecl *tu = context.getTranslationUnitDecl();

    llvm::DenseMap<const clang::ValueDecl *,
                   llvm::SmallVector<const clang::FunctionDecl *, 4>>
        slotFunctions;
    llvm::DenseSet<const clang::ValueDecl *> slotNull;
    CarrierSet slotTop;

    // Pass 1 (r2 review F1/F3/F4): every static-storage carrier, at file or
    // block scope, keyed by its canonical decl, with its initializer.
    auto noteSlot = [&](const clang::VarDecl *var) {
      if (!var || !var->hasGlobalStorage() || !isFnPtrCarrierType(var->getType()))
        return;
      const clang::VarDecl *canon = var->getCanonicalDecl();
      if (globalFptrVars.count(canon))
        return;
      const clang::VarDecl *initDecl = nullptr;
      const clang::Expr *init = canon->getAnyInitializer(initDecl);
      const bool defined =
          canon->hasDefinition(context) != clang::VarDecl::DeclarationOnly;
      globalFptrVars[canon] = defined && !init; // static storage zero-init
      if (!defined)
        slotTop.insert(canon); // external-definition: writers not visible
      if (init) {
        bool hasNull = false;
        if (!collectRhsFunctions(init, slotFunctions[canon], hasNull))
          slotTop.insert(canon);
        if (hasNull)
          slotNull.insert(canon);
      }
    };
    std::function<void(const clang::Stmt *)> collectLocalSlots =
        [&](const clang::Stmt *stmt) {
          if (!stmt)
            return;
          if (const auto *ds = llvm::dyn_cast<clang::DeclStmt>(stmt))
            for (const clang::Decl *d : ds->decls())
              noteSlot(llvm::dyn_cast<clang::VarDecl>(d));
          for (const clang::Stmt *child : stmt->children())
            collectLocalSlots(child);
        };
    for (const clang::Decl *decl : tu->decls()) {
      if (const auto *vd = llvm::dyn_cast<clang::VarDecl>(decl))
        noteSlot(vd);
      else if (const auto *fd = llvm::dyn_cast<clang::FunctionDecl>(decl))
        if (fd->doesThisDeclarationHaveABody() && !fd->isImplicit())
          collectLocalSlots(fd->getBody());
    }

    // Address-of a static-storage carrier anywhere outside a function body,
    // e.g. `static handler_t *pp = &g;` (review iteration 2).
    std::function<void(const clang::Stmt *)> noteFileScopeAddrOf =
        [&](const clang::Stmt *stmt) {
          if (!stmt)
            return;
          if (const auto *uo = llvm::dyn_cast<clang::UnaryOperator>(stmt))
            if (uo->getOpcode() == clang::UO_AddrOf)
              if (const clang::ValueDecl *vd = carrierDeclFromExpr(uo->getSubExpr()))
                if (globalFptrVars.count(vd)) {
                  addressTakenSlots.insert(vd);
                  slotTop.insert(vd);
                }
          for (const clang::Stmt *child : stmt->children())
            noteFileScopeAddrOf(child);
        };
    for (const clang::Decl *decl : tu->decls())
      if (const auto *vd = llvm::dyn_cast<clang::VarDecl>(decl))
        noteFileScopeAddrOf(vd->getInit());

    // Pass 2: per-function global writes, callees, escapes.
    llvm::DenseMap<const clang::FunctionDecl *,
                   llvm::SmallPtrSet<const clang::FunctionDecl *, 4>>
        callees;
    for (const clang::Decl *decl : tu->decls()) {
      const auto *fd = llvm::dyn_cast<clang::FunctionDecl>(decl);
      if (!fd || !fd->doesThisDeclarationHaveABody() || fd->isImplicit())
        continue;
      functionFptrWrites[fd];
      callees[fd];

      std::function<void(const clang::Stmt *)> scan = [&](const clang::Stmt *stmt) {
        if (!stmt)
          return;
        if (const auto *call = llvm::dyn_cast<clang::CallExpr>(stmt)) {
          const clang::FunctionDecl *direct = call->getDirectCallee();
          const clang::FunctionDecl *definition =
              direct ? direct->getDefinition() : nullptr;
          // A weak definition may be replaced at link time.
          if (definition && definition->isWeak())
            definition = nullptr;
          if (definition)
            callees[fd].insert(definition);
          else if (!isCarrierFreeBuiltinCall(call))
            opaqueFunctions.insert(fd);
        }
        // r2 review F6: any address-of a carrier is an escape, not only a
        // direct call argument (`pp = &h; init(pp);`, `s.p = &h`).
        if (const auto *uo = llvm::dyn_cast<clang::UnaryOperator>(stmt)) {
          if (uo->getOpcode() == clang::UO_AddrOf)
            if (const clang::ValueDecl *vd = carrierDeclFromExpr(uo->getSubExpr())) {
              if (globalFptrVars.count(vd)) {
                addressTakenSlots.insert(vd);
                slotTop.insert(vd);
              } else if (const auto *var = llvm::dyn_cast<clang::VarDecl>(vd)) {
                if (var->hasLocalStorage())
                  escapedLocalsByFunction[fd].insert(vd);
              }
            }
        }
        if (const auto *bo = llvm::dyn_cast<clang::BinaryOperator>(stmt)) {
          if (bo->getOpcode() == clang::BO_Assign) {
            if (const clang::ValueDecl *vd = carrierDeclFromExpr(bo->getLHS())) {
              if (globalFptrVars.count(vd)) {
                llvm::SmallVector<const clang::FunctionDecl *, 4> functions;
                bool hasNull = false;
                const bool decomposed =
                    collectRhsFunctions(bo->getRHS(), functions, hasNull);
                auto &writes = functionFptrWrites[fd];
                FptrGlobalWrite *write = nullptr;
                for (FptrGlobalWrite &candidate : writes)
                  if (candidate.carrier == vd) {
                    write = &candidate;
                    break;
                  }
                if (!write) {
                  writes.push_back(FptrGlobalWrite{});
                  write = &writes.back();
                  write->carrier = vd;
                }
                for (const clang::FunctionDecl *fn : functions) {
                  if (!llvm::is_contained(write->functions, fn))
                    write->functions.push_back(fn);
                  if (!llvm::is_contained(slotFunctions[vd], fn))
                    slotFunctions[vd].push_back(fn);
                }
                if (hasNull) {
                  write->hasNull = true;
                  slotNull.insert(vd);
                }
                if (!decomposed) {
                  write->hasTop = true;
                  slotTop.insert(vd);
                }
              }
            }
          }
        }
        for (const clang::Stmt *child : stmt->children())
          scan(child);
      };
      scan(fd->getBody());

      if (const auto *body = llvm::dyn_cast<clang::CompoundStmt>(fd->getBody())) {
        for (const clang::Stmt *child : body->body()) {
          if (containsEarlyExit(child))
            break;
          const auto *e = llvm::dyn_cast<clang::Expr>(child);
          const auto *bo = e ? llvm::dyn_cast<clang::BinaryOperator>(
                                   e->IgnoreParens())
                             : nullptr;
          if (bo && bo->getOpcode() == clang::BO_Assign)
            if (const clang::ValueDecl *vd = carrierDeclFromExpr(bo->getLHS()))
              if (globalFptrVars.count(vd))
                mustWriteSlots[fd].insert(vd);
        }
      }
    }

    // r2 review F2: close the write summaries over direct callees.  The sets
    // only grow, so the fixpoint terminates (bounded by globals x functions)
    // and recursion is safe.
    bool changed = true;
    while (changed) {
      changed = false;
      for (auto &kv : callees) {
        const clang::FunctionDecl *caller = kv.first;
        for (const clang::FunctionDecl *callee : kv.second) {
          if (opaqueFunctions.count(callee) && opaqueFunctions.insert(caller).second)
            changed = true;
          auto calleeWrites = functionFptrWrites.find(callee);
          if (calleeWrites == functionFptrWrites.end() || callee == caller)
            continue;
          const llvm::SmallVector<FptrGlobalWrite, 4> copy = calleeWrites->second;
          auto &writes = functionFptrWrites[caller];
          for (const FptrGlobalWrite &w : copy) {
            FptrGlobalWrite *dst = nullptr;
            for (FptrGlobalWrite &candidate : writes)
              if (candidate.carrier == w.carrier) {
                dst = &candidate;
                break;
              }
            if (!dst) {
              writes.push_back(FptrGlobalWrite{});
              dst = &writes.back();
              dst->carrier = w.carrier;
              changed = true;
            }
            for (const clang::FunctionDecl *fn : w.functions)
              if (!llvm::is_contained(dst->functions, fn)) {
                dst->functions.push_back(fn);
                changed = true;
              }
            if (w.hasNull && !dst->hasNull) {
              dst->hasNull = true;
              changed = true;
            }
            if (w.hasTop && !dst->hasTop) {
              dst->hasTop = true;
              changed = true;
            }
          }
        }
      }
    }

    for (const auto &kv : globalFptrVars) {
      llvm::SmallVector<const clang::FunctionDecl *, 4> functions;
      auto it = slotFunctions.find(kv.first);
      if (it != slotFunctions.end())
        functions = it->second;
      table.setSlotSolution(kv.first, std::move(functions),
                            kv.second || slotNull.count(kv.first),
                            slotTop.count(kv.first) != 0);
    }
  }

  void finalizeEntry(FptrCFGEntry &entry) const {
    clang::SourceManager &sm = context.getSourceManager();
    entry.targets.erase(
        llvm::remove_if(entry.targets,
                        [](const FptrCFGTarget &t) { return !t.decl; }),
        entry.targets.end());
    auto locationKey = [&sm](const FptrCFGTarget &target) {
      clang::PresumedLoc loc = sm.getPresumedLoc(target.decl->getLocation());
      return std::make_tuple(target.qualifiedName,
                             std::string(loc.isValid() ? loc.getFilename() : ""),
                             loc.isValid() ? loc.getLine() : 0,
                             loc.isValid() ? loc.getColumn() : 0,
                             target.decl);
    };
    llvm::sort(entry.targets.begin(), entry.targets.end(),
               [&locationKey](const FptrCFGTarget &a, const FptrCFGTarget &b) {
                 return locationKey(a) < locationKey(b);
               });
  }

  void solveFunction(const clang::Decl *decl, FptrCFGTable &table) {
    const auto *fd = llvm::dyn_cast<clang::FunctionDecl>(decl);
    if (!fd || !fd->doesThisDeclarationHaveABody() || fd->isImplicit())
      return;
    guardOverflow = false;
    if (hasUnsupportedControlFlow(fd->getBody())) {
      table.markApproximated(fd); // goto/combined control flow: M2c; logical: AST path
      return;                     // S6 falls back to the unchanged AST path
    }
    ternaryConditions.clear();
    caseCondition.clear();
    caseGuard.clear();
    defaultGuard.clear();
    collectControlLabels(fd->getBody());

    clang::CFG::BuildOptions options;
    options.setAllAlwaysAdd();
    std::unique_ptr<clang::CFG> cfg =
        clang::CFG::buildCFG(fd, fd->getBody(), &context, options);
    if (!cfg || cfg->size() == 0) {
      table.markApproximated(fd);
      return; // S6 falls back to the unchanged AST path
    }

    llvm::DenseMap<const clang::CFGBlock *, unsigned> color;
    std::set<std::pair<const clang::CFGBlock *, const clang::CFGBlock *>>
        backEdges;
    findBackEdges(&cfg->getEntry(), color, backEdges);

    std::vector<const clang::CFGBlock *> postOrder;
    llvm::DenseSet<const clang::CFGBlock *> seen;
    buildPostOrder(&cfg->getEntry(), seen, postOrder);
    llvm::DenseMap<const clang::CFGBlock *, unsigned> rank;
    for (unsigned i = 0; i < postOrder.size(); ++i)
      rank[postOrder[postOrder.size() - 1 - i]] = i;

    // D31.b: only assignments/tests that are control dependent on a branch
    // inherit that branch's guard.  Post-dominance gives the exact set of
    // controlling blocks; unrelated switch arms therefore leave h's guard
    // alone (F67).
    clang::ControlDependencyCalculator controlDependencies(cfg.get());
    llvm::DenseMap<const clang::ValueDecl *, llvm::DenseSet<const clang::CFGBlock *>>
        carrierDefBlocks;
    llvm::DenseMap<const clang::Expr *, CarrierSet> ternaryCarriers;
    auto noteTernaryCarrier = [&](const clang::Expr *rhs,
                                  const clang::ValueDecl *vd) {
      if (!rhs || !vd)
        return;
      // r2 review F9 / D3: collect every nested ternary condition (stripping
      // function-value casts and accepting GNU `c ?: g`).
      llvm::SmallVector<const clang::Expr *, 4> conds;
      collectTernaryConditions(rhs, conds);
      for (const clang::Expr *cond : conds)
        ternaryCarriers[cond].insert(vd);
    };
    llvm::DenseSet<const clang::Expr *> ternaryCalleeConditions;
    llvm::DenseSet<const clang::CFGBlock *> ternaryCalleeBlocks;
    for (clang::CFGBlock *block : *cfg) {
      for (const clang::CFGElement &element : *block) {
        auto stmtElement = element.getAs<clang::CFGStmt>();
        if (!stmtElement)
          continue;
        const clang::Stmt *stmt = stmtElement->getStmt();
        if (!stmt)
          continue;
        if (const auto *ds = llvm::dyn_cast<clang::DeclStmt>(stmt)) {
          for (const clang::Decl *d : ds->decls())
            if (const auto *vd = llvm::dyn_cast<clang::VarDecl>(d))
              if (isFnPtrCarrierType(vd->getType())) {
                carrierDefBlocks[vd].insert(block);
                noteTernaryCarrier(vd->getInit(), vd);
              }
        }
        if (const auto *bo = llvm::dyn_cast<clang::BinaryOperator>(stmt))
          if (bo->getOpcode() == clang::BO_Assign)
            if (const clang::ValueDecl *vd = carrierDeclFromExpr(bo->getLHS())) {
              carrierDefBlocks[vd].insert(block);
              noteTernaryCarrier(bo->getRHS(), vd);
            }
        if (const auto *call = llvm::dyn_cast<clang::CallExpr>(stmt))
          if (!call->getDirectCallee()) {
            llvm::SmallVector<const clang::Expr *, 4> conds;
            collectTernaryConditions(peelCallable(call->getCallee()), conds);
            if (!conds.empty()) {
              ternaryCalleeBlocks.insert(block);
              for (const clang::Expr *cond : conds)
                ternaryCalleeConditions.insert(cond);
            }
          }
      }
    }

    using SpanKey = std::tuple<std::string, unsigned, unsigned>;
    auto spanKeyFor = [this](const clang::CallExpr *call) -> SpanKey {
      // B5 (C15): match CastHistoryVisitor::sourceSpan and fptrCallAtSpan by
      // spelling the call location so macro-expanded calls retain D31 facts.
      clang::SourceManager &sm = context.getSourceManager();
      clang::PresumedLoc loc =
          sm.getPresumedLoc(sm.getSpellingLoc(call->getExprLoc()));
      return SpanKey{loc.isValid() ? std::string(loc.getFilename()) : "",
                     loc.isValid() ? loc.getLine() : 0,
                     loc.isValid() ? loc.getColumn() : 0};
    };

    auto isUnguarded = [](const FptrCFGTarget &element) {
      return llvm::any_of(element.guardAlternatives,
                          [](const FptrGuardConjunction &conjunction) {
                            return conjunction.empty() ||
                                   isAbsorbedConjunction(conjunction);
                          });
    };

    auto slotElement = [](const clang::ValueDecl *vd,
                          const llvm::SmallVector<FptrGuardConjunction, 4>
                              &guards) {
      FptrCFGTarget element = makeElement(
          FptrElementKind::Slot, qualifiedNameOf(vd), "", guards);
      element.slotDecl = vd;
      return element;
    };

    llvm::DenseMap<const clang::CallExpr *,
                   llvm::SmallVector<FptrCFGTarget, 4>>
        callTargets;
    std::map<SpanKey, FptrCallElements> callElementFlags;
    llvm::DenseMap<const clang::CFGBlock *, FptrPathState> inState;

    std::vector<clang::CFGBlock *> worklist{&cfg->getEntry()};
    llvm::DenseSet<clang::CFGBlock *> queued{&cfg->getEntry()};
    FptrPathState &entryState = inState[&cfg->getEntry()];
    entryState.pathGuards.push_back(FptrGuardConjunction());
    for (const clang::ParmVarDecl *param : fd->parameters()) {
      if (!isFnPtrCarrierType(param->getType()))
        continue;
      entryState.values[param].push_back(makeElement(
          FptrElementKind::Param, "$" + std::to_string(param->getFunctionScopeIndex()),
          "", entryState.pathGuards));
    }
    for (const auto &kv : globalFptrVars) {
      const auto *var = llvm::dyn_cast<clang::VarDecl>(kv.first);
      if (var && var->isStaticLocal() &&
          var->getParentFunctionOrMethod() !=
              llvm::cast<clang::DeclContext>(fd))
        continue; // another function's block-scope static: not nameable here
      entryState.values[kv.first].push_back(
          slotElement(kv.first, entryState.pathGuards));
    }

    const unsigned cap = 16u * static_cast<unsigned>(cfg->size());
    unsigned transfers = 0;
    bool capped = false;
    bool targetOverflow = false;

    auto enqueue = [&](clang::CFGBlock *block) {
      if (!queued.insert(block).second)
        return;
      worklist.push_back(block);
      llvm::sort(worklist.begin(), worklist.end(),
                 [&rank](const clang::CFGBlock *a, const clang::CFGBlock *b) {
                   return rank.lookup(a) < rank.lookup(b);
                 });
    };

    auto setTop = [](FptrPathState &state, const clang::ValueDecl *vd,
                     llvm::StringRef reason) {
      state.values[vd].clear();
      state.values[vd].push_back(topElement(reason, state.pathGuards));
    };

    auto applyCallEffects = [&](FptrPathState &state,
                                const clang::CallExpr *call) {
      const clang::FunctionDecl *definition = nullptr;
      if (const clang::FunctionDecl *direct = call->getDirectCallee())
        definition = direct->getDefinition();
      // r2 review F2: only a callee whose transitive effect is known gets a
      // summary; everything else clobbers every global, as before.
      if (definition && definition->isWeak())
        definition = nullptr;
      const bool carrierFreeBuiltin = !definition && isCarrierFreeBuiltinCall(call);
      const bool opaque = !carrierFreeBuiltin &&
                          (!definition || opaqueFunctions.count(definition));
      auto summary = opaque ? functionFptrWrites.end()
                            : functionFptrWrites.find(definition);
      for (const auto &global : globalFptrVars) {
        if (!state.values.count(global.first))
          continue; // not live in this function (another function's static)
        if (opaque || addressTakenSlots.count(global.first)) {
          setTop(state, global.first, "call-clobbered");
          continue;
        }
        const FptrGlobalWrite *write = nullptr;
        if (summary != functionFptrWrites.end())
          for (const FptrGlobalWrite &candidate : summary->second)
            if (candidate.carrier == global.first) {
              write = &candidate;
              break;
            }
        if (!write)
          continue; // the callee and its callees never write this global
        // Weak update unless the callee itself writes the global on every
        // path that returns; then every value after the call comes from the
        // callee's (transitive) writes.
        auto must = mustWriteSlots.find(definition);
        const bool strong = must != mustWriteSlots.end() &&
                            must->second.count(global.first);
        llvm::SmallVector<FptrCFGTarget, 4> written;
        for (const clang::FunctionDecl *fn : write->functions) {
          FptrCFGTarget element;
          element.decl = fn;
          element.qualifiedName = qualifiedNameOf(fn);
          element.guardAlternatives = state.pathGuards;
          written.push_back(std::move(element));
        }
        if (write->hasNull)
          written.push_back(
              makeElement(FptrElementKind::Null, "null", "", state.pathGuards));
        if (write->hasTop)
          written.push_back(topElement("callee-unsupported-rhs", state.pathGuards));
        if (strong)
          state.values[global.first] = std::move(written);
        else
          mergeTargets(state.values[global.first], written, maxTargets,
                       targetOverflow);
      }
      auto escaped = escapedLocalsByFunction.find(fd);
      if (escaped != escapedLocalsByFunction.end())
        for (const clang::ValueDecl *vd : escaped->second)
          setTop(state, vd, "escaped");
    };

    // r2 review F6: a store through a pointer may write any escaped local or
    // address-taken global.
    auto applyIndirectStore = [&](FptrPathState &state) {
      auto escaped = escapedLocalsByFunction.find(fd);
      if (escaped != escapedLocalsByFunction.end())
        for (const clang::ValueDecl *vd : escaped->second)
          setTop(state, vd, "escaped-store");
      for (const clang::ValueDecl *vd : addressTakenSlots)
        if (state.values.count(vd))
          setTop(state, vd, "escaped-store");
    };

    // Flags from the latest visit of each call.  The transfer is monotone, so
    // the last visit sees a superset of earlier states; OR-ing visits would
    // keep a `must` from a first pass that had not yet seen the loop's
    // assignment (r2 review F7).
    llvm::DenseMap<const clang::CallExpr *, FptrCallElements> lastCallFlags;
    auto recordCall = [&](const clang::CallExpr *call,
                          const llvm::SmallVector<FptrCFGTarget, 4> &elements) {
      FptrCallElements flags;
      llvm::SmallVector<FptrCFGTarget, 4> functions;
      bool definedReaches = false; // some element other than undef/null
      bool unguardedUndef = false, unguardedNull = false;
      for (const FptrCFGTarget &element : elements) {
        switch (element.kind) {
        case FptrElementKind::Function:
          functions.push_back(element);
          definedReaches = true;
          break;
        case FptrElementKind::Param:
          flags.hasParam = true;
          definedReaches = true;
          break;
        case FptrElementKind::Slot: {
          flags.hasSlot = true;
          for (const clang::FunctionDecl *fn : table.slotFunctionsFor(element.slotDecl)) {
            FptrCFGTarget resolved;
            resolved.decl = fn;
            resolved.qualifiedName = qualifiedNameOf(fn);
            resolved.guardAlternatives = element.guardAlternatives;
            resolved.viaBackEdge = element.viaBackEdge;
            functions.push_back(std::move(resolved));
            definedReaches = true;
          }
          if (table.slotHasTop(element.slotDecl)) {
            flags.hasTop = true; // r2 review F1/F4/F6: slot writers unknown
            definedReaches = true;
          }
          if (table.slotHasNull(element.slotDecl) && !element.nonNullRefined) {
            functions.push_back(makeElement(FptrElementKind::Null, "null", "",
                                            element.guardAlternatives));
            flags.hasNull = true;
            unguardedNull = unguardedNull || isUnguarded(element);
          }
          break;
        }
        case FptrElementKind::Undef:
          flags.hasUndef = true;
          unguardedUndef = unguardedUndef || isUnguarded(element);
          break;
        case FptrElementKind::Null:
          flags.hasNull = true;
          unguardedNull = unguardedNull || isUnguarded(element);
          break;
        case FptrElementKind::Top:
          flags.hasTop = true;
          definedReaches = true;
          break;
        }
      }
      // r2 review F7: `must` only when nothing but undef/null reaches the
      // call; a path that assigns a target makes the UB path `may`.
      flags.undefMust = unguardedUndef && !definedReaches;
      flags.nullMust = unguardedNull && !definedReaches;
      mergeTargets(callTargets[call], functions, maxTargets, targetOverflow);
      lastCallFlags[call] = flags;
    };

    auto relevantForEdge =
        [this, &controlDependencies, &carrierDefBlocks, &ternaryCarriers](
            const clang::CFGBlock *pred, const clang::CFGBlock *succ,
            const std::optional<FptrGuardEvidence> &evidence) {
          CarrierSet relevant;
          if (evidence) {
            collectCarriersFromExpr(evidence->condition, relevant);
            const clang::Expr *key =
                evidence->condition->IgnoreParenImpCasts();
            auto tri = ternaryCarriers.find(key);
            if (tri != ternaryCarriers.end())
              relevant.insert(tri->second.begin(), tri->second.end());
          }
          clang::CFGBlock *controlling =
              const_cast<clang::CFGBlock *>(pred);
          for (const auto &kv : carrierDefBlocks) {
            for (const clang::CFGBlock *defBlock : kv.second) {
              const llvm::SmallVector<clang::CFGBlock *, 4> &dependencies =
                  controlDependencies.getControlDependencies(
                      const_cast<clang::CFGBlock *>(defBlock));
              if (llvm::is_contained(dependencies, controlling)) {
                relevant.insert(kv.first);
                break;
              }
            }
          }
          return relevant;
        };

    while (!worklist.empty()) {
      clang::CFGBlock *block = worklist.front();
      worklist.erase(worklist.begin());
      queued.erase(block);
      if (transfers++ >= cap) {
        capped = true;
        table.markCapped(fd);
        break;
      }

      FptrPathState state = inState[block];
      for (const clang::CFGElement &element : *block) {
        auto stmtElement = element.getAs<clang::CFGStmt>();
        if (!stmtElement)
          continue;
        const clang::Stmt *stmt = stmtElement->getStmt();
        if (!stmt)
          continue;

        if (const auto *ds = llvm::dyn_cast<clang::DeclStmt>(stmt)) {
          for (const clang::Decl *d : ds->decls()) {
            const auto *vd = llvm::dyn_cast<clang::VarDecl>(d);
            if (!vd || !isFnPtrCarrierType(vd->getType()))
              continue;
            // r2 review F3: a block-scope static keeps its value across
            // calls; its Slot element (seeded at entry) already holds the
            // initializer, so no strong update and no undef here.
            if (vd->hasGlobalStorage())
              continue;
            if (vd->getInit())
              state.values[vd] =
                  targetsOf(vd->getInit(), state, /*copySite=*/true,
                            &targetOverflow);
            else
              state.values[vd].assign(
                  1, makeElement(FptrElementKind::Undef, "undef", "",
                                 state.pathGuards));
          }
          continue;
        }

        if (const auto *bo = llvm::dyn_cast<clang::BinaryOperator>(stmt)) {
          if (bo->getOpcode() != clang::BO_Assign)
            continue;
          const auto *vd = carrierDeclFromExpr(bo->getLHS());
          if (vd)
            state.values[vd] =
                targetsOf(bo->getRHS(), state, /*copySite=*/true,
                          &targetOverflow);
          else if (!llvm::isa<clang::DeclRefExpr>(
                       bo->getLHS()->IgnoreParenImpCasts()))
            // `*pp = f`, `s->fp = f`, `*(void **)&h = ...`: any store
            // through an lvalue may alias an escaped carrier.
            applyIndirectStore(state);
          continue;
        }

        if (const auto *call = llvm::dyn_cast<clang::CallExpr>(stmt)) {
          if (call->getDirectCallee()) {
            applyCallEffects(state, call);
            continue;
          }
          const clang::Expr *callee = peelCallable(call->getCallee());
          if (!callee) {
            FptrCallElements &flags = callElementFlags[spanKeyFor(call)];
            flags.hasTop = true;
            applyCallEffects(state, call);
            continue;
          }
          if (isUnmodeledStorageCallee(callee)) {
            applyCallEffects(state, call);
            continue;
          }
          recordCall(call,
                     targetsOf(callee, state, /*copySite=*/false,
                               &targetOverflow));
          applyCallEffects(state, call);
        }
      }

      for (auto it = block->succ_begin(); it != block->succ_end(); ++it) {
        clang::CFGBlock *succ = it->getReachableBlock();
        if (!succ)
          continue;
        std::optional<FptrGuardEvidence> evidence = edgeEvidence(block, succ);
        FptrPathState next = state;
        bool calleeTernaryEdge =
            evidence && evidence->condition &&
            ternaryCalleeConditions.count(
                evidence->condition->IgnoreParenImpCasts());
        if (!calleeTernaryEdge && evidence) {
          // D5: an enclosing `if` controlling a direct ternary callee block
          // must still label `pathGuards` even when no carrier is relevant.
          for (const clang::CFGBlock *callBlock : ternaryCalleeBlocks) {
            const llvm::SmallVector<clang::CFGBlock *, 4> &deps =
                controlDependencies.getControlDependencies(
                    const_cast<clang::CFGBlock *>(callBlock));
            if (llvm::is_contained(deps, block)) {
              calleeTernaryEdge = true;
              break;
            }
          }
        }
        applyEdge(next, evidence, relevantForEdge(block, succ, evidence),
                  calleeTernaryEdge);
        if (backEdges.count({block, succ})) {
          // M2c / Q3: guards gathered in a previous iteration are temporally
          // stale after a back edge (e.g., `s = 1; continue;` in F51 or
          // `r-- > 0; goto again;` in F50).  Reset to labelable `[]` so fresh
          // assignments inside the next iteration still receive same-iteration
          // guards (d6) while carried-over targets stay marked viaBackEdge.
          next.pathGuards.assign(1, FptrGuardConjunction());
          for (auto &kv : next.values)
            for (FptrCFGTarget &target : kv.second) {
              target.viaBackEdge = true;
              target.guardAlternatives.assign(1, FptrGuardConjunction());
            }
        }
        if (mergeState(inState[succ], next, maxTargets, targetOverflow))
          enqueue(succ);
      }
    }

    if (capped || targetOverflow) {
      // S6 treats any recorded entry as authoritative.  A real cap or target
      // overflow therefore falls back to the AST L0 path; unsupported RHS and
      // UB elements are now sound entries, not a reason to fall back.
      table.markCapped(fd);
      table.markApproximated(fd);
      return;
    }
    if (guardOverflow)
      table.markApproximated(fd);

    for (const auto &kv : lastCallFlags) {
      FptrCallElements &stored = callElementFlags[spanKeyFor(kv.first)];
      const FptrCallElements &flags = kv.second;
      stored.hasParam = stored.hasParam || flags.hasParam;
      stored.hasSlot = stored.hasSlot || flags.hasSlot;
      stored.hasUndef = stored.hasUndef || flags.hasUndef;
      stored.hasNull = stored.hasNull || flags.hasNull;
      stored.hasTop = stored.hasTop || flags.hasTop;
      stored.undefMust = stored.undefMust || flags.undefMust;
      stored.nullMust = stored.nullMust || flags.nullMust;
    }
    for (const auto &kv : callTargets) {
      FptrCFGEntry entry;
      entry.targets.append(kv.second.begin(), kv.second.end());
      // r2 review F5: a Top/Param element makes the target set partial.
      auto flags = lastCallFlags.find(kv.first);
      if (flags != lastCallFlags.end())
        entry.incomplete = flags->second.hasTop || flags->second.hasParam;
      finalizeEntry(entry);
      const clang::Expr *raw = kv.first->getCallee();
      const clang::Expr *peeled = peelCallable(raw);
      const clang::Expr *key = peeled ? peeled : raw;
      table.record(key, fptrStripFunctionValueCasts(key), std::move(entry));
    }
    for (const auto &kv : callElementFlags)
      table.recordCallElements(kv.first, kv.second);
  }
};

// ---------------------------------------------------------------------------
// D30 — dispatch correlation (reporting evidence only).
//
// A multi-target indirect call is classified by how its selector relates to
// the subject passed as the argument.  This never changes target sets, guards
// or categories; it is evidence the category layer can consume later.
// ---------------------------------------------------------------------------

inline unsigned fptrCallArgIndexFromDetail(const std::string &detail) {
  const size_t pos = detail.rfind("arg");
  if (pos == std::string::npos)
    return 0;
  size_t i = pos + 3;
  unsigned value = 0;
  bool any = false;
  while (i < detail.size() &&
         std::isdigit(static_cast<unsigned char>(detail[i]))) {
    value = value * 10 + static_cast<unsigned>(detail[i] - '0');
    ++i;
    any = true;
  }
  return any ? value : 0;
}

// Peel member/index/deref/cast syntax down to the base object declaration.
inline const clang::ValueDecl *fptrBaseObject(const clang::Expr *expr) {
  while (expr) {
    expr = expr->IgnoreParenImpCasts();
    if (const auto *member = llvm::dyn_cast<clang::MemberExpr>(expr)) {
      expr = member->getBase();
      continue;
    }
    if (const auto *index = llvm::dyn_cast<clang::ArraySubscriptExpr>(expr)) {
      expr = index->getBase();
      continue;
    }
    if (const auto *unary = llvm::dyn_cast<clang::UnaryOperator>(expr)) {
      if (unary->getOpcode() == clang::UO_Deref) {
        expr = unary->getSubExpr();
        continue;
      }
      break;
    }
    if (const auto *cast = llvm::dyn_cast<clang::CastExpr>(expr)) {
      expr = cast->getSubExpr();
      continue;
    }
    break;
  }
  if (const auto *ref = llvm::dyn_cast_or_null<clang::DeclRefExpr>(expr))
    return ref->getDecl();
  return nullptr;
}

// True when the selector condition and the call argument are rooted in the
// same object, for example `switch (o->tag)` selecting `o->data`.
inline bool fptrSharesBaseObject(const clang::Expr *condition,
                                 const clang::Expr *argument) {
  if (!condition || !argument)
    return false;
  condition = condition->IgnoreParenImpCasts();
  if (const auto *unary = llvm::dyn_cast<clang::UnaryOperator>(condition)) {
    if (unary->getOpcode() == clang::UO_LNot)
      return fptrSharesBaseObject(unary->getSubExpr(), argument);
  }
  if (const auto *binary = llvm::dyn_cast<clang::BinaryOperator>(condition)) {
    if (binary->isLogicalOp() || binary->isComparisonOp())
      return fptrSharesBaseObject(binary->getLHS(), argument) ||
             fptrSharesBaseObject(binary->getRHS(), argument);
  }
  const clang::ValueDecl *conditionBase = fptrBaseObject(condition);
  const clang::ValueDecl *argumentBase = fptrBaseObject(argument);
  return conditionBase && argumentBase && conditionBase == argumentBase;
}

inline const clang::CallExpr *
fptrCallAtSpan(const clang::FunctionDecl *subject, const SourceSpan &span) {
  if (!subject || !subject->hasBody() || span.line == 0)
    return nullptr;
  clang::SourceManager &sm = subject->getASTContext().getSourceManager();
  llvm::SmallVector<const clang::Stmt *, 32> stack{subject->getBody()};
  while (!stack.empty()) {
    const clang::Stmt *stmt = stack.pop_back_val();
    if (const auto *call = llvm::dyn_cast<clang::CallExpr>(stmt)) {
      const clang::PresumedLoc loc =
          sm.getPresumedLoc(sm.getSpellingLoc(call->getExprLoc()));
      if (loc.isValid() && loc.getLine() == span.line &&
          loc.getColumn() == span.column)
        return call;
    }
    for (const clang::Stmt *child : stmt->children())
      if (child)
        stack.push_back(child);
  }
  return nullptr;
}

// F65/F66: CFG-aware fn-type cast UB classification.  Evaluates every CFG
// target reaching each indirect call (falling back to AST resolution when no
// CFG entry exists or the entry is incomplete) and takes the worst ubKind.
inline std::map<std::tuple<std::string, unsigned, unsigned>, std::string>
fnTypeCastUbKindsWithCFG(const clang::FunctionDecl *subject,
                         const FptrCFGTable &table) {
  using SpanKey = std::tuple<std::string, unsigned, unsigned>;
  std::map<SpanKey, std::string> out;
  if (!subject || !subject->hasBody())
    return out;
  clang::ASTContext &context = subject->getASTContext();
  clang::SourceManager &sm = context.getSourceManager();
  const std::map<SpanKey, std::string> astFallback = fnTypeCastUbKinds(subject);

  std::function<void(const clang::Stmt *)> walk = [&](const clang::Stmt *stmt) {
    if (!stmt)
      return;
    if (const auto *call = llvm::dyn_cast<clang::CallExpr>(stmt)) {
      if (!call->getDirectCallee()) {
        const clang::PresumedLoc loc =
            sm.getPresumedLoc(sm.getSpellingLoc(call->getExprLoc()));
        if (loc.isValid()) {
          const SpanKey key{loc.getFilename() ? loc.getFilename() : "",
                            loc.getLine(), loc.getColumn()};
          clang::QualType via =
              call->getCallee()->IgnoreParenImpCasts()->getType();
          if (via->isFunctionType())
            via = context.getPointerType(via);
          const clang::Expr *calleeKey = fptrPeelCallable(call->getCallee());
          const clang::Expr *strippedKey =
              fptrStripFunctionValueCasts(calleeKey);
          const FptrCFGEntry *cfgEntry =
              table.lookup(strippedKey ? strippedKey : calleeKey);
          if (!cfgEntry && calleeKey)
            cfgEntry = table.lookup(calleeKey);
          if (cfgEntry && via->isFunctionPointerType()) {
            for (const FptrCFGTarget &target : cfgEntry->targets) {
              if (!target.decl)
                continue;
              const std::string kind =
                  classifyFnTypeCast(context, target.decl, via, call);
              if (kind != "none") {
                std::string &prev = out[key];
                if (fptrUbKindRank(kind) > fptrUbKindRank(prev))
                  prev = kind;
              }
            }
          }
          if (!cfgEntry || cfgEntry->incomplete) {
            auto fb = astFallback.find(key);
            if (fb != astFallback.end() && fb->second != "none") {
              std::string &prev = out[key];
              if (fptrUbKindRank(fb->second) > fptrUbKindRank(prev))
                prev = fb->second;
            }
          }
        }
      }
    }
    for (const clang::Stmt *child : stmt->children())
      walk(child);
  };
  walk(subject->getBody());
  return out;
}

inline void annotateDispatchCorrelation(
    IndirectCallResolutionFacet &facet,
    const std::vector<PointerUseRecord> *uses,
    const clang::FunctionDecl *subject, const FptrCFGTable &table) {
  using namespace detail_fptr;
  if (!uses || !subject || facet.sites.empty())
    return;

  // F65/F66: refine site/facet ubKind over CFG targets + K&R prototypes before
  // dispatch-correlation checks (so single-target sites are covered too).
  const std::map<std::tuple<std::string, unsigned, unsigned>, std::string>
      cfgUbKinds = fnTypeCastUbKindsWithCFG(subject, table);
  facet.signatureMismatch = false;
  facet.ubKind = "none";
  for (IndirectCallSiteFacet &site : facet.sites) {
    site.signatureMismatch = false;
    site.ubKind = "none";
    const auto ub = cfgUbKinds.find(spanKey(site.span));
    if (ub != cfgUbKinds.end() && ub->second != "none") {
      site.signatureMismatch = true;
      site.ubKind = ub->second;
    }
    facet.signatureMismatch = facet.signatureMismatch || site.signatureMismatch;
    if (fptrUbKindRank(site.ubKind) > fptrUbKindRank(facet.ubKind))
      facet.ubKind = site.ubKind;
  }
  if (facet.signatureMismatch && facet.ubKind == "none")
    facet.ubKind = "signature-incompatible";

  // Single-target sites are not a dispatch-correlation question; skip the AST
  // walk unless at least one site has several targets.
  bool hasMultiTargetSite = false;
  for (const IndirectCallSiteFacet &site : facet.sites)
    if (site.targets.size() > 1) {
      hasMultiTargetSite = true;
      break;
    }
  if (!hasMultiTargetSite)
    return;

  bool anyUnrelated = false;
  bool anyObjectCorrelated = false;
  bool anySingleView = false;

  for (IndirectCallSiteFacet &site : facet.sites) {
    if (site.targets.size() <= 1)
      continue;
    const clang::CallExpr *call = fptrCallAtSpan(subject, site.span);
    if (!call) {
      anyUnrelated = true;
      continue;
    }

    // The view type is what each target accesses the subject through.  Prefer
    // the access type; fall back to the pointer type only when no composed
    // record carries an access type.  Mixing the two for one target would
    // create a false second "view" from the same proof.
    std::map<std::string, std::set<std::string>> accessViews;
    std::map<std::string, std::set<std::string>> pointerViews;
    unsigned argIndex = 0;
    for (const PointerUseRecord &use : *uses) {
      if (spanKey(use.span) != spanKey(site.span))
        continue;
      if (isIndirectCallAnchor(use))
        argIndex = fptrCallArgIndexFromDetail(use.detail);
      if (!isComposedTargetRecord(use))
        continue;
      const std::string name = targetName(use.provenance);
      if (name.empty())
        continue;
      if (use.accessType && !use.accessType->empty())
        accessViews[name].insert(*use.accessType);
      if (!use.pointerType.empty())
        pointerViews[name].insert(use.pointerType);
    }

    bool singleView = true;
    std::set<std::string> firstView;
    for (const std::string &name : site.targets) {
      const auto accessIt = accessViews.find(name);
      const auto pointerIt = pointerViews.find(name);
      const std::set<std::string> *views = nullptr;
      if (accessIt != accessViews.end() && !accessIt->second.empty())
        views = &accessIt->second;
      else if (pointerIt != pointerViews.end() && !pointerIt->second.empty())
        views = &pointerIt->second;
      if (!views || views->size() != 1) {
        singleView = false;
        break;
      }
      if (firstView.empty())
        firstView = *views;
      else if (*views != firstView) {
        singleView = false;
        break;
      }
    }
    if (singleView) {
      site.dispatchCorrelation = "single-view";
      anySingleView = true;
      continue;
    }

    // Object correlation: a guard selector rooted in the same object as the
    // subject argument.  `per-iteration-subject` needs fresh-subject loop
    // evidence that the M2 CFG does not model, so those sites stay unrelated.
    bool correlated = false;
    const clang::Expr *calleeKey = fptrPeelCallable(call->getCallee());
    const clang::Expr *strippedKey = fptrStripFunctionValueCasts(calleeKey);
    const FptrCFGEntry *entry =
        table.lookup(strippedKey ? strippedKey : calleeKey);
    if (!entry && calleeKey)
      entry = table.lookup(calleeKey);
    if (entry && argIndex < call->getNumArgs()) {
      const clang::Expr *argument = call->getArg(argIndex);
      for (const FptrCFGTarget &target : entry->targets) {
        bool nameMatches = site.targets.count(target.qualifiedName) != 0;
        if (!nameMatches && target.decl)
          nameMatches =
              site.targets.count(target.decl->getNameAsString()) != 0;
        if (!nameMatches)
          continue;
        if (target.viaBackEdge)
          continue;
        for (const FptrGuardConjunction &conjunction :
             target.guardAlternatives)
          for (const FptrGuardEvidence &evidence : conjunction)
            if (fptrSharesBaseObject(evidence.condition, argument))
              correlated = true;
      }
    }
    if (correlated) {
      site.dispatchCorrelation = "object-correlated";
      anyObjectCorrelated = true;
    } else {
      site.dispatchCorrelation = "unrelated";
      anyUnrelated = true;
    }
  }

  // Conservative aggregation: any unrelated site keeps the whole subject
  // unrelated; object correlation is stronger evidence than a single view.
  if (anyUnrelated)
    facet.dispatchCorrelation = "unrelated";
  else if (anyObjectCorrelated)
    facet.dispatchCorrelation = "object-correlated";
  else if (anySingleView)
    facet.dispatchCorrelation = "single-view";
}

// ---------------------------------------------------------------------------
// Backbone seam helpers (06-backbone-contract.md S6/S8)
// ---------------------------------------------------------------------------

// S6 helper: format the CFG selection guard for `target` at `calleeExpr` using
// the visitor's expression printer so guard text stays byte-identical.
// Returns true when `table` matched `target` (setting `guardOut` to nullopt
// for an unguarded path or to the formatted Guard); returns false when the
// caller should fall through to AST L0 guard lookup.
template <typename ExprPrinter>
inline bool fptrCFGSelectionGuardForTarget(
    const FptrCFGTable &table, const clang::Expr *calleeExpr,
    const clang::FunctionDecl *target, std::optional<Guard> &guardOut,
    ExprPrinter &&printExpr) {
  if (!target || !calleeExpr)
    return false;
  const clang::Expr *cfgKey = fptrStripFunctionValueCasts(calleeExpr);
  const FptrCFGEntry *cfgEntry = table.lookup(cfgKey ? cfgKey : calleeExpr);
  if (!cfgEntry)
    cfgEntry = table.lookup(calleeExpr);
  if (!cfgEntry)
    return false;
  for (const FptrCFGTarget &candidate : cfgEntry->targets) {
    if (candidate.decl != target)
      continue;
    if (candidate.viaBackEdge) {
      // M2c: a target carried across a loop/goto back edge is temporally
      // selected across iterations, not mutually exclusively guarded by a
      // single-iteration selector (F50, F51).
      guardOut = std::nullopt;
      return true;
    }
    std::vector<std::string> alternatives;
    bool sawUnguarded = false;
    bool sawUnknown = false;
    for (const FptrGuardConjunction &conjunction :
         candidate.guardAlternatives) {
      std::string text;
      for (const FptrGuardEvidence &evidence : conjunction) {
        // D31.c: a widened `[*]` is a may-guard with unknown condition.
        // Do not render it as an unconditional path or invent text.
        if (evidence.unknown) {
          sawUnknown = true;
          continue;
        }
        const std::string condition = printExpr(evidence.condition);
        if (condition.empty())
          continue;
        const std::string piece =
            evidence.polarity ? condition : "!(" + condition + ")";
        text += text.empty() ? "(" + piece + ")" : " && (" + piece + ")";
      }
      if (conjunction.empty()) {
        // A genuinely empty conjunction means this target is reachable
        // without any guard on that path.
        sawUnguarded = true;
      } else if (!text.empty()) {
        alternatives.push_back(text);
      }
    }
    // An empty conjunction means the target is reachable without any guard.
    // It absorbs `[*]`: an unconditional path is known, not unknown.
    if (sawUnguarded) {
      guardOut = std::nullopt;
      return true;
    }
    if (sawUnknown || candidate.guardUnknown) {
      guardOut = Guard{"[*]", "unknown"};
      return true;
    }
    if (alternatives.empty()) {
      guardOut = std::nullopt;
      return true;
    }
    if (alternatives.size() == 1) {
      guardOut = Guard{alternatives.front(), "if-then"};
      return true;
    }
    std::string joined;
    for (size_t i = 0; i < alternatives.size(); ++i) {
      if (i)
        joined += " || ";
      joined += "(" + alternatives[i] + ")";
    }
    guardOut = Guard{joined, "disj"};
    return true;
  }
  return false;
}

// S8 helper: a parametric callback formal is "closed" when the function has at
// least one in-TU direct caller and every caller binds each function-pointer
// formal to a resolved target (D12 parametricClosure).
template <typename EdgeRange>
inline std::optional<bool>
fptrCallbackFormalsClosed(const clang::FunctionDecl *fd,
                          const EdgeRange &namedCallEdges) {
  if (!fd)
    return std::nullopt;
  const clang::FunctionDecl *canon = fd->getCanonicalDecl();
  std::vector<unsigned> fnFormals;
  for (unsigned i = 0; i < fd->getNumParams(); ++i) {
    clang::QualType qt = fd->getParamDecl(i)->getType();
    if (!qt.isNull() && qt.getCanonicalType()->isFunctionPointerType())
      fnFormals.push_back(i);
  }
  bool sawCaller = false;
  for (const auto &edge : namedCallEdges) {
    if (!edge.callee || edge.callee->getCanonicalDecl() != canon)
      continue;
    sawCaller = true;
    for (unsigned k : fnFormals) {
      bool resolved = false;
      for (const auto &actual : edge.resolvedHigherOrderActuals)
        resolved = resolved ||
                   (actual.calleeFunctionParamIndex == k && actual.target);
      if (!resolved)
        return false;
    }
  }
  return sawCaller;
}

} // namespace cast_history
