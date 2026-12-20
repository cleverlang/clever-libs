# Security Policy

## Cryptographic Audit Status

Packages under `crypto/` (`pq`, `tls`, `x509`, `passcheck`, `auth`, `ssh`, `wg`) are pure-CleverLang implementations with machine-checked properties and differential tests where documented in each package's `README.md`, **but have not yet received an independent third-party cryptographic audit**. Evaluate them accordingly before relying on them in high-assurance production environments.

## Reporting a Vulnerability

Please report security vulnerabilities privately via GitHub Security Advisories on this repository instead of opening a public issue.
