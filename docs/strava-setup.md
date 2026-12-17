# Setting up Strava upload

Rides go from the device to your phone over Bluetooth and from your phone to Strava. Strava does
not let a web page finish its login on its own: one step needs your Strava app's secret, which
must not sit in a web page. A tiny Cloudflare Worker that you own does that step and passes
uploads through. It stores nothing.

You do this once. It takes about 15 minutes and costs nothing.

## 1. Create a Strava API application

1. Sign in at [strava.com/settings/api](https://www.strava.com/settings/api).
2. Fill in the form:
   - **Application Name:** ComputerHog (anything you like)
   - **Category:** Training
   - **Website:** `https://jackson-smith0.github.io/ComputerHog/`
   - **Authorization Callback Domain:** `jackson-smith0.github.io`
3. Note the **Client ID** and **Client Secret**. Keep the secret private.

A new Strava application can connect only its owner's account until Strava reviews it. That is
all you need for your own rides.

## 2. Deploy the relay to Cloudflare

You need Node.js on your computer and a free Cloudflare account
([dash.cloudflare.com/sign-up](https://dash.cloudflare.com/sign-up)).

1. In `tools/strava_relay/wrangler.toml`, put your Client ID between the quotes of
   `STRAVA_CLIENT_ID = ""`. Leave `ALLOWED_ORIGIN` as it is unless you serve the phone page somewhere else.
2. From `tools/strava_relay/`, run:

   ```bash
   npx wrangler login
   ```

   ```bash
   npx wrangler deploy
   ```

   It prints the Worker's address, for example
   `https://computerhog-relay.<your-name>.workers.dev`. Note it.
3. Store the secret in the Worker (paste the Client Secret when asked):

   ```bash
   npx wrangler secret put STRAVA_CLIENT_SECRET
   ```

## 3. Connect the phone page

1. On your iPhone, open `https://jackson-smith0.github.io/ComputerHog/` in the Bluefy browser.
2. Open the **Rides** tab. In the Strava card, paste the Worker address into **Relay address** and
   tap **Set up Strava**. The page asks the relay for your Client ID, so there is nothing else to type.
3. Tap **Connect Strava**.
4. Strava asks you to allow ComputerHog to upload activities. Allow it. You come back to the page,
   which now says it is connected.

From then on, opening the page after a ride connects to the device, pulls new rides and uploads
them. The page keeps your Strava sign-in on the phone and renews it by itself.

## What the relay trusts

The relay answers only requests whose `Origin` header is in `ALLOWED_ORIGIN`. A browser sets that
header itself, so another website cannot use your relay from someone's browser. A program outside
a browser can write any `Origin` it likes, though, so the header does not prove a request came from
your page. What keeps your Strava account safe is the sign-in the page holds:

- The page keeps your Strava refresh token in the phone browser's storage for its web address
  (`https://jackson-smith0.github.io`). Every GitHub Pages site of the same GitHub account shares
  that address, so a page on another of that account's Pages sites could read the token.
- Anyone who has the refresh token can use your relay to get new access tokens for as long as you
  stay connected. The page only asks Strava for permission to upload activities
  (`activity:write`), so that is all such a token can do: it cannot read your rides or change your
  profile.
- To end it, tap **Disconnect Strava** and remove ComputerHog under
  [strava.com/settings/apps](https://www.strava.com/settings/apps). That makes every token Strava
  gave out for it useless.

If you fork ComputerHog, serve the phone page from your own GitHub Pages site, so the token sits
under your own address, and set `ALLOWED_ORIGIN` and the Strava Authorization Callback Domain to
it. Keeping the refresh token in the Worker (in Workers KV) instead of on the phone would remove
the first point; the relay does not do that yet.

## If something goes wrong

- **"Could not reach the relay":** check the Worker address. Opening `<address>/config` in a
  desktop browser answers `Forbidden`; that is expected, the relay only answers the phone page.
- **Strava says the redirect is invalid:** the Authorization Callback Domain in step 1 must be
  exactly `jackson-smith0.github.io`.
- **Uploads fail with "Authorization Error":** tap **Disconnect Strava**, then **Connect Strava**
  again.
- **"Strava refused the relay's app settings":** `STRAVA_CLIENT_ID` or `STRAVA_CLIENT_SECRET` on
  the Worker is wrong. Fix it (`npx wrangler secret put STRAVA_CLIENT_SECRET`) and tap Retry; your
  Strava sign-in on the phone is kept.
- **"The relay did not answer in time":** the relay or Strava took longer than 30 seconds (two
  minutes for an upload). Tap Retry.
- **"This browser cannot compress the ride":** uploading needs Chrome, or Safari 16.4 or later.
- To stop uploads, tap **Disconnect Strava** on the page, and remove ComputerHog under
  [strava.com/settings/apps](https://www.strava.com/settings/apps).
