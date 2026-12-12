#!/usr/bin/env python3
"""Fail closed on missing, truncated, skipped or failed Boost test reports."""
import argparse
import pathlib
import sys
import xml.etree.ElementTree as ET

REQUIRED = {
    "austrabyte_consensus_tests": (
        "genesis_and_reduction_boundaries", "launch_and_smartnode_allocations",
        "reject_incorrect_classified_subsidy_amounts", "lifetime_issuance_and_rounding",
        "collateral_tier_boundaries", "maturity_and_confirmation_boundaries", "asset_burn_charges",
    ),
    "austrabyte_genesis_tests": (
        "zero_premine_and_independent_serialization", "verified_development_genesis",
    ),
    "austrabyte_network_tests": (
        "approved_defaults_and_reward_transition", "offline_profile_and_no_inherited_authority",
        "network_and_address_separation",
    ),
    "austrabyte_reward_transition_tests": (
        "launch_continues_until_first_eligible_node", "first_eligible_and_later_absence",
        "reject_unknown_or_inconsistent_state", "conservation_across_subsidy_eras",
    ),
    "austrabyte_coinbase_tests": (
        "launch_and_first_payee", "outage_and_competing_parent_histories",
        "malformed_outputs_and_redirects", "context_and_fee_bounds", "all_subsidy_eras_and_terminal_history",
    ),
    "austrabyte_native_coinbase_tests": ("serialized_coinbase_outputs", "invalid_native_transactions"),
    "austrabyte_fund_tests": ("canonical_script_and_bad_keys", "actual_p2sh_two_signature_threshold"),
    "austrabyte_smartnode_tests": (
        "all_collateral_tiers_and_grace_boundaries", "activation_and_fifty_confirmations",
        "payee_order_and_grace_in_selection", "incomplete_and_inconsistent_parent_state_fails_closed",
        "competing_branches_and_invalid_coinbase", "terminal_zero_share_does_not_start_history",
    ),
    "austrabyte_native_smartnode_tests": ("snapshot_binding_and_authentication", "history_records_staging_and_rollback"),
    "austrabyte_native_money_tests": (
        "native_subsidy_and_profile_isolation", "checked_amount_accumulation",
        "native_output_and_block_checks", "native_input_maturity_and_fees", "live_paths_remain_disabled",
    ),
    "austrabyte_payment_rules_tests": (
        "all_eras_and_reward_states", "mandatory_destinations_and_amount_bounds",
        "precheck_is_not_full_reward_validation",
    ),
    "austrabyte_native_payment_tests": (
        "pinned_fund_and_genesis_parent", "real_transaction_fees_and_burn",
        "first_payment_and_branch_specific_outage", "malformed_native_candidate_payments",
    ),
    "austrabyte_native_registration_tests": (
        "current_tier_at_every_registration_boundary", "external_collateral_ownership_and_parent_binding",
        "invalid_payload_destination_and_operator_split", "candidate_registration_and_actual_last_paid",
        "upgrade_with_old_collateral_spend_and_no_grace_reset",
        "service_update_authorization_and_ordinary_fees", "registrar_key_rotation_and_later_service_revival",
        "revocation_requires_operator_and_owner_recovery", "update_conflicts_and_expired_collateral",
        "persistent_genesis_and_atomic_candidate_rollback", "persistent_disk_reopen_and_branch_switch",
        "persistent_missing_corrupt_and_noncanonical_records", "collateral_schedule_rpc",
    ),
    "austrabyte_native_connect_tests": (
        "signed_spends_fees_and_private_overlay", "maturity_relative_locks_and_asset_exclusion",
        "isolated_genesis_and_reject_unmined_candidate",
        "first_real_ghostrider_block_smoke", "connected_disk_reopen_and_mismatched_tip",
        "competing_proof_of_work_branches", "body_undo_restores_spent_inputs",
        "best_work_branch_selection_and_rollback", "independent_nodes_serialized_block_sync",
        "persistent_undo_restart_branch_switch", "persistent_block_history_reconstruction",
        "committed_replay_recovers_coin_database", "startup_selects_verified_coin_generation",
        "development_mempool_admission_and_revalidation", "development_mempool_relay_import",
        "development_mempool_disk_restore", "development_wallet_authenticated_keystore",
        "development_wallet_balance_accounting", "development_wallet_offline_signing",
    ),
}
INHERITED = ("amount_tests", "pow_tests", "multisig_tests", "evo_dip3_activation_tests", "miner_tests", "wallet_tests")


def number(element, name):
    value = element.attrib.get(name)
    if value is None or not value.isascii() or not value.isdecimal():
        raise ValueError(f"missing or invalid {name} in {element.get('name')}")
    return int(value)


def require_pass(element):
    if element.get("result") != "passed":
        raise ValueError(f"not passed: {element.get('name')}")
    if number(element, "assertions_passed") == 0:
        raise ValueError(f"no assertions executed: {element.get('name')}")


def unique_named(parent, tag, name):
    matches = [e for e in parent.findall(tag) if e.get("name") == name]
    if len(matches) != 1:
        raise ValueError(f"expected exactly one {tag} named {name}, found {len(matches)}")
    return matches[0]


def verify(path, suite=None):
    root = ET.parse(path).getroot()
    if root.tag != "TestResult" or len(root) != 1 or root[0].tag != "TestSuite":
        raise ValueError("not a detailed Boost test report")
    master = root[0]
    require_pass(master)
    for attr in ("test_cases_failed", "test_cases_aborted", "test_cases_timed_out"):
        if number(master, attr) != 0:
            raise ValueError(f"failed, aborted or timed out tests: {attr}")
    cases = 0
    assertions = 0
    for name in (suite,) if suite else REQUIRED:
        section = unique_named(master, "TestSuite", name)
        require_pass(section)
        for attr in ("test_cases_failed", "test_cases_aborted", "test_cases_timed_out"):
            if number(section, attr) != 0:
                raise ValueError(f"nonzero {attr}: {name}")
        for case_name in REQUIRED[name]:
            case = unique_named(section, "TestCase", case_name)
            require_pass(case)
            for attr in ("assertions_failed", "warnings_failed", "expected_failures"):
                if number(case, attr) != 0:
                    raise ValueError(f"nonzero {attr}: {case_name}")
            cases += 1
            assertions += number(case, "assertions_passed")
    if not suite:
        for name in INHERITED:
            section = unique_named(master, "TestSuite", name)
            require_pass(section)
            if number(section, "test_cases_passed") == 0:
                raise ValueError(f"no inherited cases completed: {name}")
    return cases, assertions


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=pathlib.Path)
    parser.add_argument("--suite", choices=tuple(REQUIRED))
    args = parser.parse_args()
    try:
        cases, assertions = verify(args.report, args.suite)
    except (OSError, ET.ParseError, ValueError) as exc:
        print(f"REPORT REJECTED: {exc}", file=sys.stderr)
        return 1
    print(f"REPORT VERIFIED: {cases} required AustraByte cases, {assertions} assertions")
    return 0


if __name__ == "__main__":
    sys.exit(main())
