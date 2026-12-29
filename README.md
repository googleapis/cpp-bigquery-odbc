# ODBC Driver For BigQuery

This repository contains the source of ODBC Driver for interacting with
[Cloud BigQuery](https://cloud.google.com/bigquery/).

Refer the
[documentation](https://docs.cloud.google.com/bigquery/docs/odbc-for-bigquery#install_and_configure_the_odbc_driver)
to download the driver.

## Column privileges

On success, `SQLColumnPrivileges` always returns the eight standard ODBC columns
and zero rows. The driver does not report BigQuery column permissions. You
cannot determine whether a user has access to a column from this result.

## Contributing changes

See [`CONTRIBUTING.md`](/CONTRIBUTING.md) for details on how to contribute to
this project, including how to build and test your changes as well as how to
properly format your code.
