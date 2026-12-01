# Setting up Supabase for race results

How to get race results going from the BeaglePlay to Supabase, where the website reads them.
Start to finish, this takes about 20 minutes. The table itself is in
[supabase-schema.md](supabase-schema.md). This guide is the steps.

```
board: race saved to data/UFLI_races.csv ──HTTPS POST──▶ Supabase table race_results ◀── website reads
```

Supabase is optional. Without it the board saves every race to `data/UFLI_races.csv` and
nothing else changes. Once it's set up, the board uploads each race in the background. Races
saved while there was no internet go up later, on their own.

## What you need

- A Supabase account (free tier is enough): <https://supabase.com>
- SSH access to the BeaglePlay (`ssh debian@<board-ip>`)
- The board on a network with internet (Settings → Wi-Fi on the touchscreen)

> **Already have a project?** If the website team has already created the Supabase project and
> the `race_results` table, skip to [step 3](#3-get-the-url-and-the-key) and ask them for the URL
> and key. Check the table has every column in [supabase-schema.md](supabase-schema.md). If any
> are missing, run the migration there.

---

## 1. Create the project

1. Sign in at <https://supabase.com/dashboard> and click **New project**.
2. Pick the organization, then give it a name (e.g. `ruff-races`).
3. Set a **database password**. Save it in your team's password manager. The board never needs
   it, but you will if you ever connect to the database directly.
4. Pick the region closest to the track, then **Create new project**. It takes a minute or two.

## 2. Create the table

1. In the project, open **SQL Editor** (left sidebar) → **New query**.
2. Paste this and click **Run**:

```sql
create table race_results (
  id           bigint generated always as identity primary key,
  board_id     text not null,
  heat         int  not null,
  race         int  not null,
  lane         text not null,                -- "Left" / "Right"
  start_time   timestamptz,
  splits_ms    double precision[],           -- FirstPass, Dog1..Dog9
  race_time    text,                         -- ms with 3 decimals, or "DNF"
  modified_at  timestamptz,
  operator     text,
  start_ms     double precision,             -- reaction time vs green (negative = left early)
  early_pass   boolean[],
  winner       boolean not null default false,
  false_starts int     not null default 0,
  unique (board_id, race, lane)
);

alter table race_results enable row level security;
create policy "board insert" on race_results for insert to anon with check (true);
create policy "public read"  on race_results for select to anon using (true);
```

3. Open **Table Editor**. `race_results` should be there, empty.

What those last three lines do: **Row Level Security** (RLS) is on, so the public key can do only
what a policy allows. The board can **insert** rows and anyone can **read** them (the website).
Nobody with the public key can change or delete a result.

> Copy this SQL into the website repo's migrations too (see the note in
> [supabase-schema.md](supabase-schema.md)), so both repos describe the same table.

## 3. Get the URL and the key

Open **Project Settings** (gear icon) → **API Keys** (on older dashboards: **API**).

| You need | Where | Looks like | Goes in |
|---|---|---|---|
| Project URL | **Project Settings → Data API** (older: top of the **API** page) | `https://abcdefghijkl.supabase.co` | `SUPABASE_URL` |
| Public key | The **anon / public** key. On newer dashboards it's under **Legacy API keys**, or use the **publishable** key (`sb_publishable_…`) | a long `eyJ…` token, or `sb_publishable_…` | `SUPABASE_KEY` |

> **Never use the `service_role` or secret key (`sb_secret_…`) on the board.** It skips every RLS
> policy: anyone who gets it off the board can delete or rewrite all results. The public key is
> safe to put on the board and in the website, because RLS limits it to insert and read.

## 4. Test the key from your laptop

Before touching the board, check that the URL, the key and the table all work. This sends
exactly what the board sends. Fill in the first two lines:

```bash
URL=https://abcdefghijkl.supabase.co
KEY=paste-the-public-key-here

curl -i "$URL/rest/v1/race_results?on_conflict=board_id,race,lane" \
  -H "apikey: $KEY" \
  -H "Authorization: Bearer $KEY" \
  -H "Content-Type: application/json" \
  -H "Prefer: resolution=ignore-duplicates,return=minimal" \
  -d '[{"board_id":"setup-test","heat":1,"race":1,"lane":"Left","start_time":null,
        "splits_ms":[1234.5,5678.9],"race_time":"5678.900","modified_at":null,"operator":"test",
        "start_ms":-12.3,"early_pass":[false,false],"winner":true,"false_starts":0}]'
```

- **`HTTP/2 201`**: it works. The row is in **Table Editor**. Run it again and you get 201 with
  no second row: duplicates are skipped, which is what lets the board resend safely.
- Anything else: see [Troubleshooting](#troubleshooting).

Delete the test row afterwards: **Table Editor** → select the row → **Delete**. You can't delete
it with the public key, because there's no delete policy.

## 5. Configure the board

```bash
ssh debian@<board-ip>
sudo nano /etc/ruff/firmware.env
```

Fill in the three Supabase lines (`setup.sh` created the file, so they're already there):

```
SUPABASE_URL=https://abcdefghijkl.supabase.co
SUPABASE_KEY=paste-the-public-key-here
BOARD_ID=ruff-board-1
```

- `BOARD_ID` is any name for this board. It's how you tell boards apart if there's ever more than
  one, and race numbers only need to be unique per board. **Pick it once and keep it**: if you
  change it, the board's old races get uploaded again under the new name.
- No quotes and no spaces around `=`.
- All three must be set. If any is blank, upload is off and the board runs CSV-only.

Save (Ctrl+O, Enter, Ctrl+X), then restart the firmware and watch its log:

```bash
sudo systemctl restart firmware
journalctl -u firmware -f
```

You should see:

```
supabase: uploading as board 'ruff-board-1'
```

If the CSV already has races in it, they go up straight away (`supabase: uploaded races 1-12 (24 rows)`).

## 6. Check with a real race

Run a heat (or press READY, START, STOP on the GUI's Remote screen). When it finishes, the log
shows:

```
saved as race 13
supabase: uploaded races 13-13 (2 rows)
```

And there are two new rows in **Table Editor**, one per lane.

---

## How it behaves (so nothing surprises you)

- **The CSV comes first.** A race is written to `data/UFLI_races.csv` before it's uploaded, so an
  upload problem can never lose a race.
- **No internet, no problem.** Failed uploads retry every 2 s, backing off to once a minute.
  When the network comes back they go up in order.
- **Reboots and power cuts.** The highest uploaded race is kept in `data/last_synced_race`. At
  boot the board resends every race after it. Resending is harmless, because the unique key
  skips rows already there.
- **Resend everything** (e.g. into a new, empty project): stop the firmware, delete
  `data/last_synced_race` in the repo folder on the board, start it again.
- **Dates.** The board has no clock battery. Until it gets internet time (NTP), `start_time` and
  `modified_at` can be wrong, and the log warns about it for each race. Race *times* (splits,
  final times) aren't affected, because they use a separate clock.
- **Heat number.** Every race is currently saved as heat 1 (TODO in `state_machine.cpp`).

## Troubleshooting

Look at `journalctl -u firmware -f`. Every upload problem is logged with Supabase's own reply.

| Log / curl says | Means | Fix |
|---|---|---|
| `sync disabled (SUPABASE_URL / SUPABASE_KEY / BOARD_ID not set), CSV only` | One of the three is blank or misspelled | Step 5; then `sudo systemctl restart firmware` |
| `failed: Couldn't resolve host name` / `Timeout` | No internet, or a typo in the URL | Check Wi-Fi (Settings screen), and `ping supabase.com` on the board. It retries on its own |
| HTTP **401**, `Invalid API key` / `No API key found` | Wrong or truncated key | Copy the key again (step 3) |
| HTTP **404**, `relation … does not exist` / `Could not find the table` | Table missing, or a different project's URL | Step 2, in the project the URL points at |
| HTTP **400**, `Could not find the '…' column` | The table is an older version missing a column | Run the migration in [supabase-schema.md](supabase-schema.md) |
| HTTP **401/403**, `new row violates row-level security policy` | The insert policy is missing | Run the two `create policy` lines from step 2 |
| HTTP **400**, `no unique or exclusion constraint matching the ON CONFLICT specification` | The unique key is missing or different | The table needs `unique (board_id, race, lane)` |
| Rows in Supabase but the **website** shows nothing | The read policy is missing, or the website uses another project | Run the `public read` policy line, and compare the website's URL with the board's |

A 4xx error won't fix itself, so the board logs it loudly on every retry. Fix the cause and the
waiting races go up on the next try: no restart needed.
