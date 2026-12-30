# Template-exact NFT blend (craft gate)

Educational AtomicAssets **craft** gate: multiset template match, ownership from **chain rows**, burn or treasury input disposition, unsent action bodies. Pure TypeScript — no wasm, no broadcast.

| Doc | Role |
| --- | --- |
| [EDUCATION.md](EDUCATION.md) | Beginner → masterclass |
| [WORKED-EXAMPLES.md](WORKED-EXAMPLES.md) | 1001×2+1002, desk, refusals |
| [TIPS.md](TIPS.md) | Production design choices |
| [SECURITY.md](SECURITY.md) | Closed vs open risks |
| [SOURCES.md](SOURCES.md) | docs.wax.io + AtomicAssets |

**Official:** [atomicassets-contract](https://github.com/pinknetworkx/atomicassets-contract) · [How-To AtomicAssets](https://docs.wax.io/build/tutorials/howto_atomicassets).

```bash
npm test
```

MIT — Pixel Journey


## C++ Smart Contract (`contracts/src/px_nft_blend.cpp`)

This repository now includes a compiling Antelope / WAX C++17 contract (`px_nft_blend`) built deterministically in CI via `waxteam/cdt:v5.0.3wax02-v4.1.0`.

- **Status**: Educational example — not deployed on WAX mainnet and not audited.

### Actions & Invariants

- `setrecipe(recipe_id, collection_name, required_templates, output_schema, output_template, burn_inputs, treasury, active)`: Sorts and stores the exact multiset of required positive `template_id`s.
- `on_nft_transfer` (`[[eosio::on_notify("atomicassets::transfer")]]`):
  1. Verifies `get_first_receiver() == "atomicassets"_n` and parses `blend:<recipe_id>`.
  2. Reads each incoming `asset_id` directly from `atomicassets`'s on-chain `assets` table (scoped to `get_self()`) to verify `collection_name` and exact sorted template multiset.
  3. Either burns each input via inline `atomicassets::burnasset` or forwards the batch to `treasury`, then dispatches inline `atomicassets::mintasset` to `from` atomically (zero lingering RAM rows!).

### Common Misconceptions

- **"Trusting the `asset_ids` order in the transfer is enough."** False. Sort both `required_templates` and `supplied_templates` so a user transferring `[1002, 1001, 1001]` matches recipe `[1001, 1001, 1002]`.
- **"Any contract can mint into an AtomicAssets collection."** False. The blend contract account must be added to the collection's `authorized_accounts` and have `eosio.code` on its `active` permission.

### Read More

- [WAX AtomicAssets Tutorial](https://docs.wax.io/build/tutorials/howto_atomicassets)
- [AtomicAssets Contract Reference](https://github.com/pinknetworkx/atomicassets-contract)
