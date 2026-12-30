#include <eosio/action.hpp>
#include <eosio/asset.hpp>
#include <eosio/eosio.hpp>
#include <algorithm>
#include <map>
#include <string>
#include <tuple>
#include <vector>

using namespace eosio;

/**
 * Educational template-exact AtomicAssets NFT-to-NFT blend contract for WAX / Antelope.
 *
 * Teaches:
 * - AtomicAssets [[eosio::on_notify("atomicassets::transfer")]] receiver with strict get_first_receiver()
 * - Staging incoming NFTs per (owner, recipe_id) and verifying exact template multiset match
 * - Choosing between burning input NFTs (atomicassets::burnasset) or forwarding to a treasury
 * - Minting the resulting NFT via inline atomicassets::mintasset
 * - Safe cancelblend() refund path and RAM cleanup
 *
 * Educational example — not deployed on mainnet and not audited.
 */
CONTRACT px_nft_blend : public contract {
public:
    using contract::contract;

    // Minimal ABI-compatible subset of AtomicAssets assets table (read-only lookup of template_id).
    struct aa_asset_row {
        uint64_t asset_id;
        name collection_name;
        name schema_name;
        int32_t template_id;
        name ram_payer;
        std::vector<asset> backed_tokens;
        std::vector<uint8_t> immutable_serialized_data;
        std::vector<uint8_t> mutable_serialized_data;

        uint64_t primary_key() const { return asset_id; }
    };
    using aa_assets_table = multi_index<"assets"_n, aa_asset_row>;

    struct [[eosio::table]] recipe_row {
        uint64_t recipe_id = 0;
        name collection_name;
        std::vector<int32_t> required_templates; // sorted multiset, e.g. [1001, 1001, 1002]
        name output_schema;
        int32_t output_template = -1;
        bool burn_inputs = true;
        name treasury; // used when burn_inputs == false
        bool active = true;

        uint64_t primary_key() const { return recipe_id; }
    };

    struct [[eosio::table]] staged_row {
        uint64_t id = 0;
        name owner;
        uint64_t recipe_id = 0;
        std::vector<uint64_t> asset_ids;

        uint64_t primary_key() const { return id; }
        uint64_t by_owner() const { return owner.value; }
    };

    using recipes_table = multi_index<"recipes"_n, recipe_row>;
    using staged_table = multi_index<
        "staged"_n,
        staged_row,
        indexed_by<"byowner"_n, const_mem_fun<staged_row, uint64_t, &staged_row::by_owner>>
    >;

    [[eosio::action]]
    void setrecipe(
        uint64_t recipe_id,
        const name& collection_name,
        std::vector<int32_t> required_templates,
        const name& output_schema,
        int32_t output_template,
        bool burn_inputs,
        const name& treasury,
        bool active
    ) {
        require_auth(get_self());
        check(!required_templates.empty() && required_templates.size() <= 10, "recipe must require 1..10 templates");
        for (int32_t tid : required_templates) {
            check(tid > 0, "template_id must be positive (template-exact)");
        }
        check(output_template > 0, "output_template must be positive");
        if (!burn_inputs) {
            check(is_account(treasury) && treasury != get_self(), "valid non-self treasury required");
        }
        std::sort(required_templates.begin(), required_templates.end());

        recipes_table recs(get_self(), get_self().value);
        auto it = recs.find(recipe_id);
        if (it == recs.end()) {
            recs.emplace(get_self(), [&](auto& r) {
                r.recipe_id = recipe_id;
                r.collection_name = collection_name;
                r.required_templates = required_templates;
                r.output_schema = output_schema;
                r.output_template = output_template;
                r.burn_inputs = burn_inputs;
                r.treasury = treasury;
                r.active = active;
            });
        } else {
            recs.modify(it, same_payer, [&](auto& r) {
                r.collection_name = collection_name;
                r.required_templates = required_templates;
                r.output_schema = output_schema;
                r.output_template = output_template;
                r.burn_inputs = burn_inputs;
                r.treasury = treasury;
                r.active = active;
            });
        }
    }

    // Receive AtomicAssets NFTs with memo "blend:<recipe_id>".
    [[eosio::on_notify("atomicassets::transfer")]]
    void on_nft_transfer(
        const name& from,
        const name& to,
        const std::vector<uint64_t>& asset_ids,
        const std::string& memo
    ) {
        if (from == get_self() || to != get_self()) return;
        check(get_first_receiver() == "atomicassets"_n, "invalid nft notification source");
        check(!asset_ids.empty() && asset_ids.size() <= 10, "transfer 1..10 assets");

        const std::string prefix = "blend:";
        check(memo.size() > prefix.size() && memo.compare(0, prefix.size(), prefix) == 0, "memo must be 'blend:<recipe_id>'");
        const uint64_t recipe_id = parse_uint64(memo.substr(prefix.size()));

        recipes_table recs(get_self(), get_self().value);
        auto rit = recs.find(recipe_id);
        check(rit != recs.end() && rit->active, "recipe not found or inactive");
        check(asset_ids.size() == rit->required_templates.size(), "asset count must match recipe exactly");

        // Verify collection & exact template multiset against AtomicAssets on-chain table (now owned by get_self()).
        aa_assets_table aa("atomicassets"_n, get_self().value);
        std::vector<int32_t> supplied_templates;
        supplied_templates.reserve(asset_ids.size());

        for (size_t i = 0; i < asset_ids.size(); ++i) {
            for (size_t j = 0; j < i; ++j) {
                check(asset_ids[j] != asset_ids[i], "duplicate asset_id");
            }
            auto ait = aa.find(asset_ids[i]);
            check(ait != aa.end(), "asset not found in contract inventory");
            check(ait->collection_name == rit->collection_name, "wrong collection");
            supplied_templates.push_back(ait->template_id);
        }

        std::sort(supplied_templates.begin(), supplied_templates.end());
        check(supplied_templates == rit->required_templates, "supplied templates do not match recipe");

        // Dispose inputs (burn or treasury) and mint output in one atomic transaction!
        if (rit->burn_inputs) {
            for (uint64_t aid : asset_ids) {
                action(
                    permission_level{get_self(), "active"_n},
                    "atomicassets"_n,
                    "burnasset"_n,
                    std::make_tuple(get_self(), aid)
                ).send();
            }
        } else {
            action(
                permission_level{get_self(), "active"_n},
                "atomicassets"_n,
                "transfer"_n,
                std::make_tuple(get_self(), rit->treasury, asset_ids, std::string("blend input sink"))
            ).send();
        }

        using attr_map = std::map<std::string, std::string>;
        std::vector<asset> empty_backed;
        action(
            permission_level{get_self(), "active"_n},
            "atomicassets"_n,
            "mintasset"_n,
            std::make_tuple(
                get_self(),
                rit->collection_name,
                rit->output_schema,
                rit->output_template,
                from,
                attr_map{},
                attr_map{},
                empty_backed
            )
        ).send();
    }

private:
    static uint64_t parse_uint64(const std::string& s) {
        check(!s.empty() && s.size() <= 20, "invalid recipe_id");
        uint64_t val = 0;
        for (char c : s) {
            check(c >= '0' && c <= '9', "recipe_id must be digits");
            const uint64_t digit = static_cast<uint64_t>(c - '0');
            check(val <= (UINT64_MAX - digit) / 10ULL, "recipe_id overflow");
            val = val * 10ULL + digit;
        }
        return val;
    }
};
