"""Tests of the whole program in a pseudo-terminal: the end-to-end tests of the original ded, and a
comparison of the two screens.

The program comes from the environment variable DED.
"""

import pytest

# Parts of the original that are not written yet. strict: a test that starts to pass must leave the list.
NOT_YET = """test_reading_mode test_hex_view_of_binary_file test_autocorrect_and_calc test_read_text_file_as_book
test_compare_two_files test_calculator_window_by_mouse test_switched_off_feature_leaves_menu_and_key
test_suggestion_that_reads_like_a_command test_write_block_and_export_do_not_replace_by_enter""".split()


def pytest_collection_modifyitems(items):
    for item in items:
        if item.originalname in NOT_YET:
            item.add_marker(pytest.mark.xfail(strict=True, reason="not written yet"))
