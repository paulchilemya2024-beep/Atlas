# Atlas production image.
#
# Stage 1 compiles the C++ coach engine for Linux (the shipped coach.exe is
# Windows-only and cannot run on Render). Stage 2 is a slim Node runtime that
# serves the page, the room sync, and the coach endpoint.

# --- Stage 1: build the engine --------------------------------------------
FROM gcc:14 AS engine
WORKDIR /src
COPY coach.cpp .
# Static linking so the binary runs in the slim runtime image regardless of its
# libstdc++/libgcc versions.
RUN g++ -std=c++17 -O2 -static -static-libgcc -static-libstdc++ \
        -o coach coach.cpp

# --- Stage 2: runtime ------------------------------------------------------
FROM node:20-slim
WORKDIR /app
COPY server.js index.html ./
COPY --from=engine /src/coach ./coach
# Render injects PORT at runtime; this is only the local default.
ENV PORT=3000
EXPOSE 3000
CMD ["node", "server.js"]
