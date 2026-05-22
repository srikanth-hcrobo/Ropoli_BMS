// server.js
const express = require('express');
const http = require('http');
// const socketIO = require('socket.io');
const { Server } = require('socket.io');  // Import the class from socket.io v4
const zmq = require('zeromq');

const app = express();
const server = http.createServer(app);

// pass CORS options to Socket.IO
const io = new Server(server, {
  cors: {
    origin: "*",      // or: ["http://localhost:9090"] for being exclusive
    methods: ["GET", "POST"]
  }
});

// Serve any static files from a "public" folder
app.use(express.static('public'));

// Start on port 3000
server.listen(3000, '0.0.0.0', () => {
    console.log("Socket.IO server listening on port 3000 (0.0.0.0)");
});

// ZeroMQ Subscriber
async function startZmqSubscriber() {
  const subscriber = new zmq.Subscriber();

  // The same address you used in C++: "tcp://*:5555"
  // but for the Node side, we connect to "tcp://127.0.0.1:5555"
  subscriber.connect("tcp://127.0.0.1:5555");

  // Subscribe to the "camera" topic
  subscriber.subscribe("camera");
  console.log("ZMQ subscriber connected to tcp://127.0.0.1:5555, topic 'camera'");

  // Receive messages
  for await (const [topic, frameData] of subscriber) {
    // 'frameData' is a Buffer of JPEG bytes
    io.emit('camera-frame', frameData);
  }
}

startZmqSubscriber().catch(err => {
  console.error("ZeroMQ subscriber error:", err);
});

// On client connect
io.on('connection', (socket) => {
  console.log("Client connected:", socket.id);

  socket.on('disconnect', () => {
    console.log("Client disconnected:", socket.id);
  });
});
