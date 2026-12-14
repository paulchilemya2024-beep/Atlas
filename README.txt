Open index.html for offline play. For invites run node server.js with Node 20+ and open http://localhost:3000. On a trusted shared network use the host computer's LAN IP in place of localhost on both devices. Create an invite and send the link. For remote games host this folder on a Node web service with HTTPS, a single instance and start command node server.js. Rooms disappear after restart or 24 hours idle. Casual prototype only. The browser validates moves, so use with trusted friends. Repetition and move-count draws are not implemented.

C++ chess coach
On Windows, coach.exe is included. Run node server.js, open http://localhost:3000,
choose Play, then Chess, and click Ask coach. The coach is a from-scratch
alpha-beta search engine: it generates its own moves (castling, en passant and
under-promotion included), runs iterative deepening with a quiescence search and
MVV-LVA move ordering under a ~1 second time budget, and evaluates positions by
material plus piece-square tables. It returns its best move and the opponent's
best reply. Draw rules (repetition and the fifty-move count) are not implemented.
For Linux or macOS, build with c++ -std=c++17 -O2 coach.cpp -o coach.
