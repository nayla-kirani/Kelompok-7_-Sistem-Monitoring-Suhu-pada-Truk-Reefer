<?php

namespace App\Http\Controllers;

use Illuminate\Http\JsonResponse;
use Illuminate\Http\Request;
use Illuminate\Http\Client\ConnectionException;
use Illuminate\Support\Facades\Http;

class DashboardController extends Controller
{
    private function deviceId(): string
    {
        return config('services.reefer.device_id');
    }

    private function forward(
        string $method,
        string $path,
        array $data = []
    ): JsonResponse {
        try {
            $res = Http::baseUrl(config('services.reefer.url'))
                ->withToken(config('services.reefer.token'))
                ->acceptJson()
                ->timeout(10)
                ->send(
                    $method,
                    $path,
                    $method === 'GET'
                        ? ['query' => $data]
                        : ['json' => $data]
                );

            return response()->json(
                $res->json() ?? [],
                $res->status()
            );

        } catch (ConnectionException $e) {
            return response()->json([
                'message' => 'API Go tidak bisa dihubungi',
            ], 502);
        }
    }

    public function index()
    {
        return view('dashboard', [
            'deviceId' => $this->deviceId(),
        ]);
    }

    public function latest(): JsonResponse
    {
        return $this->forward(
            'GET',
            "/api/devices/{$this->deviceId()}/latest"
        );
    }

    public function history(Request $request): JsonResponse
    {
        $data = $request->validate([
            'range' => 'sometimes|in:5m,15m,30m',
        ]);

        return $this->forward(
            'GET',
            "/api/devices/{$this->deviceId()}/history",
            ['range' => $data['range'] ?? '5m']
        );
    }

    public function events(): JsonResponse
    {
        return $this->forward(
            'GET',
            "/api/devices/{$this->deviceId()}/events",
            ['limit' => 30]
        );
    }

    public function scan(Request $request): JsonResponse
    {
        $data = $request->validate([
            'item_uid' => 'required|string|max:64',
        ]);

        return $this->forward(
            'POST',
            "/api/devices/{$this->deviceId()}/scan",
            $data
        );
    }

    public function saveItem(Request $request): JsonResponse
    {
        $data = $request->validate([
            'uid' => 'required|string|max:64',
            'name' => 'required|string|max:128',
        ]);

        return $this->forward(
            'POST',
            '/api/items',
            $data
        );
    }

    public function listBoxes(): JsonResponse
    {
        return $this->forward(
            'GET',
            '/api/boxes'
        );
    }

    public function createBoxesBulk(Request $request): JsonResponse
    {
        $data = $request->validate([
            'boxes' => 'required|array|min:1|max:100',
            'boxes.*.uid' => 'required|string|max:64|distinct',
            'boxes.*.item_name' => 'required|string|max:128',
            'boxes.*.weight_kg' => 'required|numeric|gt:0|lte:100000',
        ]);

        return $this->forward(
            'POST',
            '/api/boxes/bulk',
            $data
        );
    }

    public function updateBox(Request $request, string $uid): JsonResponse
    {
        $uid = trim($uid);

        if ($uid === '' || strlen($uid) > 64) {
            return response()->json([
                'message' => 'UID box tidak valid',
            ], 422);
        }

        $data = $request->validate([
            'item_name' => 'required|string|max:128',
            'weight_kg' => 'required|numeric|gt:0|lte:100000',
        ]);

        return $this->forward(
            'PUT',
            '/api/boxes/' . rawurlencode($uid),
            $data
        );
    }

    public function validateBox(string $uid): JsonResponse
    {
        $uid = trim($uid);

        if ($uid === '' || strlen($uid) > 64) {
            return response()->json([
                'valid' => false,
                'message' => 'UID box tidak valid',
            ], 422);
        }

        return $this->forward(
            'GET',
            '/api/boxes/' . rawurlencode($uid) . '/validate'
        );
    }

    public function createShipment(Request $request): JsonResponse
    {
        $data = $request->validate([
            'box_uid' => 'required|string|max:64',
            'driver_distributor_name' => 'required|string|max:128',
        ]);

        return $this->forward(
            'POST',
            '/api/shipments',
            $data
        );
    }

    public function latestShipment(): JsonResponse
    {
        return $this->forward(
            'GET',
            '/api/shipments/latest'
        );
    }

    public function listShipments(): JsonResponse
    {
        return $this->forward(
            'GET',
            '/api/shipments'
        );
    }

    public function getShipment(string $id): JsonResponse
    {
        return $this->forward(
            'GET',
            '/api/shipments/' . rawurlencode($id)
        );
    }

    public function updateShipment(
        Request $request,
        string $id
    ): JsonResponse {
        $data = $request->validate([
            'driver_distributor_name' => 'required|string|max:128',
            'item_name' => 'required|string|max:128',
            'weight_kg' => 'required|numeric|gt:0|lte:100000',
        ]);

        return $this->forward(
            'PUT',
            '/api/shipments/' . rawurlencode($id),
            $data
        );
    }

    public function control(Request $request): JsonResponse
    {
        $data = $request->validate([
            'command' => 'sometimes|in:COOLER_ON,COOLER_OFF,TEMP_RESET,MUTE,UNMUTE',
            'setpoint' => 'sometimes|numeric|between:17,20',
        ]);

        return $this->forward(
            'POST',
            "/api/devices/{$this->deviceId()}/control",
            $data
        );
    }
}
