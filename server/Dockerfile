# TamaPoke online Pokedex -- SvelteKit (adapter-node) + SQLite.
#
# Dokploy: point an Application at this repo with Build Path "server", type
# Dockerfile. Add a volume mounted at /data (that is where the database
# lives -- without it every redeploy starts empty), set PUBLIC_BASE_URL to the
# public https origin, and give it a domain on port 3000.

FROM node:22-bookworm-slim AS build
WORKDIR /app
# better-sqlite3 ships prebuilt binaries for this platform; the toolchain is
# only a fallback for when it cannot fetch one
RUN apt-get update && apt-get install -y --no-install-recommends python3 make g++ \
    && rm -rf /var/lib/apt/lists/*
COPY package.json package-lock.json ./
RUN npm ci
COPY . .
RUN npm test && npm run build && npm prune --omit=dev

FROM node:22-bookworm-slim
WORKDIR /app
ENV NODE_ENV=production \
    PORT=3000 \
    DATABASE_PATH=/data/tamapoke.db \
    BODY_SIZE_LIMIT=8K \
    ADDRESS_HEADER=X-Forwarded-For \
    XFF_DEPTH=1
COPY --from=build /app/build ./build
COPY --from=build /app/node_modules ./node_modules
COPY --from=build /app/package.json ./
COPY --from=build /app/src/lib/server ./src/lib/server
COPY --from=build /app/scripts ./scripts
RUN mkdir -p /data && chown node:node /data
USER node
VOLUME ["/data"]
EXPOSE 3000
HEALTHCHECK --interval=30s --timeout=5s CMD node -e "fetch('http://127.0.0.1:3000/').then(r=>process.exit(r.ok?0:1)).catch(()=>process.exit(1))"
CMD ["node", "build"]
