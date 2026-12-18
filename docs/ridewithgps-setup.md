# Setting up Ride with GPS routes

The phone page lists your Ride with GPS routes and sends one to the bike computer over Bluetooth.
Signing in to Ride with GPS needs your API client's secret, which must not sit in a web page, so a
tiny Cloudflare Worker that you own does that one step. It also passes route reads through, so the
page doesn't depend on Ride with GPS allowing calls from a browser. It stores nothing. The same
Worker can also do Strava uploads ([strava-setup.md](strava-setup.md)).

You do this once. It takes about 20 minutes and costs nothing.

## 1. Accounts and tools

1. Make a free Cloudflare account at [dash.cloudflare.com/sign-up](https://dash.cloudflare.com/sign-up)
   and verify your email. No card is needed.
2. In Terminal, check for Node.js with `node --version`. If it is missing, install it with
   `brew install node`.

## 2. Create a Ride with GPS API client

1. Sign in at [ridewithgps.com](https://ridewithgps.com) and open
   [ridewithgps.com/api/api_clients](https://ridewithgps.com/api/api_clients).
2. Create a client:
   - **Name:** ComputerHog
   - **Redirect URI:** `https://jackson-smith0.github.io/ComputerHog/` (exactly, with the slash at the end)
3. Open the client's own page (click it, or Edit). It shows an **API key** and the OAuth
   **Client ID** and **Client Secret**. Note all three and keep the secret private. If it shows
   only an **API key** and an **API secret**, use the API key as the Client ID too and the API
   secret as the Client Secret.

## 3. Deploy the relay

From `tools/strava_relay/` in the repository:

1. Sign wrangler in to Cloudflare (once): `npx wrangler login`, then **Allow** in the browser.
2. In `wrangler.toml`, put the Client ID between the quotes of `RWGPS_CLIENT_ID = ""` and the API
   key between the quotes of `RWGPS_API_KEY = ""`. Leave `RWGPS_REDIRECT_URI` and
   `ALLOWED_ORIGIN` as they are unless you serve the phone page somewhere else.
3. Deploy: `npx wrangler deploy`. The first time, wrangler may ask to register a `workers.dev`
   subdomain; answer yes and pick a name. It prints the Worker's address, for example
   `https://computerhog-relay.<your-name>.workers.dev`. Note it.
4. Store the secret in the Worker: `npx wrangler secret put RWGPS_CLIENT_SECRET`, paste the Client
   Secret when asked (nothing shows while you paste) and press Return.

## 4. Check it

```bash
curl -s -H "Origin: https://jackson-smith0.github.io" https://computerhog-relay.<your-name>.workers.dev/rwgps/config
```

It answers with your Client ID and the redirect address. Opening the address in a browser answers
`Forbidden`; that is expected, the relay only answers the phone page.

## 5. Connect the phone page

On the phone page's **Routes** tab, choose **Ride with GPS**, paste the Worker address and tap
**Connect Ride with GPS**. Ride with GPS asks you to allow ComputerHog; allow it and you come back to
your route list.

## 6. Sync on the bike computer

The bike computer can fetch your pinned routes itself over Wi-Fi (Routes, **Sync Ride with GPS**). It
uses the same relay. If you deployed the relay before this feature, deploy it again so it knows the
bike computer's requests:

```
cd ~/Desktop/ComputerHog
git pull
cd tools/strava_relay
npx wrangler deploy
```

Then sign the unit in, either way:

- **From the phone:** connect the phone page to the unit, open **Routes**, sign in to Ride with GPS
  and tap **Send sign-in**. The unit gets the page's token and syncs.
- **On the unit:** Routes, hold **Sync Ride with GPS**, **Sign in here**, then type the relay address,
  your Ride with GPS email and your password. The relay swaps them for a token
  (`POST /rwgps/login`); the unit saves only the token, in `rwgps.json`.

Pin the routes you want on the unit on ridewithgps.com. A saved Wi-Fi network is needed (Settings,
Wi-Fi), and nothing syncs during a ride.

## What the relay trusts

The relay answers browser requests only when their `Origin` header is in `ALLOWED_ORIGIN`. Requests
with no Origin (the bike computer's) may only sign in (`/rwgps/login`) and read. For Ride with GPS
it passes on only reads: you, your routes, your pinned collection, one route's details, its
outline and its TCX file. It never forwards a change to your account. The Origin check only keeps
other web pages out: a script outside a browser can send any Origin, so anyone who knows the relay's
address can use it to sign in to Ride with GPS as this app. They still need their own Ride with GPS
account, and they can't reach yours.

Ride with GPS tokens don't expire. The page keeps yours in the phone browser's storage for
`https://jackson-smith0.github.io`, which every GitHub Pages site of the same account shares.
Anyone holding it could read and change your Ride with GPS account directly, without the relay. To
end it, tap **Sign out** on the page (it revokes the token) or remove ComputerHog from your Ride with
GPS account settings. A sign-in sent to the unit from the page is that same token, so signing out on
the page also signs the unit out. The unit's own sign-in (typed on the unit) is a separate token.

Either way the unit's token gives full access to your Ride with GPS account and does not expire.
It sits in plain text in `rwgps.json` on the unit, which anyone can read in USB drive mode, so keep
the unit as you would a signed-in phone. **Sign out** on the unit forgets the token there but does not
revoke it with Ride with GPS.

## If something goes wrong

- **"This relay is not set up for Ride with GPS":** `RWGPS_CLIENT_ID` in `wrangler.toml` is empty.
  Fill it in and run `npx wrangler deploy` again.
- **"Ride with GPS refused the relay's app settings":** the Client ID or secret on the Worker is
  wrong. Run `npx wrangler secret put RWGPS_CLIENT_SECRET` again.
- **Ride with GPS says the redirect is invalid:** the Redirect URI on the API client and
  `RWGPS_REDIRECT_URI` must be the same, character for character.
- **"Ride with GPS signed you out":** tap **Connect Ride with GPS** again.
- **Unit: "No saved Wi-Fi network in range":** join a network once in Settings, Wi-Fi.
- **Unit: "Ride with GPS did not accept that email and password":** check them on ridewithgps.com,
  then sign in on the unit again.
