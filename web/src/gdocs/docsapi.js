// SPDX-FileCopyrightText: 2026 Marknote fork contributors
// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
//
// The Google Docs API over fetch, with the same sign-in as Drive (drive.file
// covers Docs that Marknote created). The Docs API must be enabled in the
// Google Cloud project of the OAuth client (docs/gdocs.md).

import { AuthError, OfflineError } from '../drive.js';
import { GET_PARAMS } from './docmodel.js';

export class DocsApi {
    /** @param tokenProvider () => string|null, the current access token */
    constructor(tokenProvider, base = 'https://docs.googleapis.com/v1') {
        this.token = tokenProvider;
        this.base = base;
    }

    async request(method, path, { query, body } = {}) {
        if (typeof navigator !== 'undefined' && navigator.onLine === false) throw new OfflineError('You are offline');
        const token = this.token();
        if (!token) throw new AuthError('Not signed in');
        const url = new URL(this.base + path);
        for (const [k, v] of Object.entries(query ?? {})) url.searchParams.set(k, v);
        let res;
        for (let attempt = 0; ; ++attempt) {
            try {
                res = await fetch(url, {
                    method,
                    headers: { Authorization: `Bearer ${token}`, ...(body ? { 'Content-Type': 'application/json' } : {}) },
                    body: body ? JSON.stringify(body) : undefined,
                });
            } catch (e) {
                throw new OfflineError(navigator.onLine === false ? 'You are offline' : `Could not reach Google Docs (${e.message})`);
            }
            if ((res.status === 429 || res.status >= 500) && attempt < 2) {
                await new Promise((r) => setTimeout(r, 800 * (attempt + 1)));
                continue;
            }
            break;
        }
        if (res.status === 401) throw new AuthError('Google sign-in expired');
        if (!res.ok) {
            let message = `${res.status}`;
            try {
                message = (await res.json()).error?.message ?? message;
            } catch {
                // not JSON
            }
            if (res.status === 403 && /has not been used|is disabled|SERVICE_DISABLED/i.test(message)) {
                message = 'the Google Docs API is not enabled in your Google Cloud project. Enable it in the Cloud console (APIs & Services › Library › Google Docs API), then try again.';
            }
            throw Object.assign(new Error(`Google Docs: ${message}`), { status: res.status });
        }
        return res.json();
    }

    create(title) {
        return this.request('POST', '/documents', { body: { title } });
    }

    get(docId) {
        return this.request('GET', `/documents/${encodeURIComponent(docId)}`, { query: GET_PARAMS });
    }

    batchUpdate(docId, requests, writeControl) {
        const body = { requests };
        if (writeControl && Object.keys(writeControl).length) body.writeControl = writeControl;
        return this.request('POST', `/documents/${encodeURIComponent(docId)}:batchUpdate`, { body });
    }
}
